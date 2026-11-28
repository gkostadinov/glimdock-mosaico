#include "model.h"
#include "operations_parse.h"
#include "agent_chat.h"
#include "machine_control.h"
#include "config.h"
#include "brand.h"
#include "brand_portal.h"
#include "pairing_policy.h"
#include "network_recovery.h"
#include <atomic>
#include <ArduinoJson.h>
#include <WiFi.h>
#include <WiFiClientSecure.h>
#include <HTTPClient.h>
#include <Preferences.h>
#include <DNSServer.h>
#include <WebServer.h>
#include <esp_heap_caps.h>
#include <esp_idf_version.h>
#include <mbedtls/platform_util.h>
#if ESP_IDF_VERSION_MAJOR >= 6
#include <psa/crypto.h>
#else
#include <mbedtls/md.h>
#endif
#include <time.h>
#include <algorithm>
#include <cstddef>
#ifndef HOMELAB_DEFAULT_SETUP_TOKEN
#define HOMELAB_DEFAULT_SETUP_TOKEN ""
#endif
Snapshot *publishedSnapshot=nullptr;
SemaphoreHandle_t dataMutex=nullptr;
NetworkState networkState;
volatile bool requestSetup=false;
namespace {
ops::Snapshot *publishedOperations=nullptr,*workingOperations=nullptr;ops::Network operationsNetwork;bool forceOperations=true;
// One Kordlet card/session chat, fetched from the collector while its page is open.
agentchat::Model *publishedChat=nullptr,*workingChat=nullptr;agentchat::State chatState;
char chatSystem[65]{},chatId[65]{};bool chatCard=true,forceChat=false;
// Machine control (machine_control.h): the list for this device, and one action at a time.
control::Model *publishedControl=nullptr,*workingControl=nullptr;control::State controlState;
bool controlWanted=false,controlPending=false,controlAck=false;char controlTargetId[65]{};uint8_t controlActionBit=0;

struct Settings {String ssid,password,endpoint,token,setupToken,ca;};
Settings cfg;
ConnectionSettings connectionPublic;ConnectionUpdate pendingConnection;bool connectionPending=false;
NodeConfiguration configurationPublic;NodeConfigDraft pendingNode;char pendingVersion[65]{},pendingDeleteId[64]{};uint8_t configPending=0;
WebServer portal(80);DNSServer dns;
bool portalActive=false,defaultPairingPending=false;uint32_t restartAt=0;
glimdock::NetworkRecovery recovery;
std::atomic<uint32_t> wifiReason{0},wifiDisconnects{0};
Snapshot *working=nullptr;
char *body=nullptr;
char requestedNode[64]{},rememberedNode[64]{};uint32_t selectionGeneration=0,lastSelectionPersist=0;bool forceFetch=false,selectionDirty=false,restoreChecked=false;
struct PsramAllocator : ArduinoJson::Allocator {
  struct alignas(std::max_align_t) Header { size_t size; };
  size_t allocated=0;
  static constexpr size_t limit=192*1024;
  void *allocate(size_t n) override {
    if(n>limit-allocated)return nullptr;
    auto *h=(Header*)heap_caps_malloc(n+sizeof(Header),MALLOC_CAP_SPIRAM|MALLOC_CAP_8BIT);
    if(!h)return nullptr;h->size=n;allocated+=n;return h+1;
  }
  void deallocate(void *p) override {if(!p)return;auto*h=((Header*)p)-1;allocated-=h->size;heap_caps_free(h);}
  void *reallocate(void *p,size_t n) override {
    if(!p)return allocate(n);auto *h=((Header*)p)-1;size_t old=h->size;
    if(n>limit-(allocated-old))return nullptr;
    auto *next=(Header*)heap_caps_realloc(h,n+sizeof(Header),MALLOC_CAP_SPIRAM|MALLOC_CAP_8BIT);
    if(!next)return nullptr;next->size=n;allocated=allocated-old+n;return next+1;
  }
};
class BoundedBody:public Stream {
 public: size_t used=0;bool overflow=false;size_t limit=MAX_JSON;explicit BoundedBody(size_t cap=MAX_JSON):limit(cap){}
 size_t write(uint8_t c)override{return write(&c,1);}
 size_t write(const uint8_t *data,size_t n)override{if(n>limit-used){overflow=true;return 0;}memcpy(body+used,data,n);used+=n;body[used]=0;return n;}
 int available()override{return 0;}int read()override{return -1;}int peek()override{return -1;}void flush()override{}
};
// HTTP/1.0 requests avoid chunked framing; unknown-size bodies must close.
void configureHttp(HTTPClient& http){
  http.useHTTP10(true);const char* headers[]={"Transfer-Encoding"};http.collectHeaders(headers,1);
}
void recordHttpCode(int code){if(code<0)recovery.failed(millis());else if(code!=200)recovery.healthy();}
bool readResponse(HTTPClient& http,BoundedBody& sink){
  String encoding=http.header("Transfer-Encoding");encoding.trim();
  if(encoding.length()&&!encoding.equalsIgnoreCase("identity")){Serial.println("HTTP body rejected: unexpected transfer encoding");return false;}
  auto* client=http.getStreamPtr();if(!client){recovery.failed(millis());return false;}
  auto result=glimdock::readBoundedBody(*client,sink,http.getSize(),sink.limit,5000,2000,[]{return millis();},[]{vTaskDelay(pdMS_TO_TICKS(5));});
  if(result==glimdock::BodyRead::Complete){recovery.healthy();return true;}
  sink.overflow=result==glimdock::BodyRead::TooLarge;
  if(!sink.overflow)recovery.failed(millis());
  Serial.printf("HTTP body stopped: %s; received %u bytes\n",sink.overflow?"size limit":result==glimdock::BodyRead::Timeout?"deadline":"incomplete",unsigned(sink.used));
  return false;
}
void status(const char *message,uint32_t generation=UINT32_MAX){xSemaphoreTake(dataMutex,portMAX_DELAY);if(generation!=UINT32_MAX&&generation!=selectionGeneration){xSemaphoreGive(dataMutex);return;}bool changed=strcmp(networkState.message,message)!=0;strlcpy(networkState.message,message,sizeof(networkState.message));networkState.wifi=WiFi.status()==WL_CONNECTED;networkState.setup=portalActive;networkState.revision++;String ip=networkState.wifi?WiFi.localIP().toString():WiFi.softAPIP().toString();strlcpy(networkState.ip,ip.c_str(),sizeof(networkState.ip));xSemaphoreGive(dataMutex);if(changed)Serial.printf("Network: %s\n",message);}
void copyText(char *to,size_t n,JsonVariantConst value,const char *fallback=""){if(value.is<const char*>())strlcpy(to,value.as<const char*>(),n);else strlcpy(to,fallback,n);}
template<size_t N>void text(char (&to)[N],JsonVariantConst v,const char *fallback=""){copyText(to,N,v,fallback);}
double number(JsonVariantConst v){return v.isNull()||!(v.is<double>()||v.is<int64_t>()||v.is<uint64_t>())?NAN:v.as<double>();}
bool descriptor(JsonObjectConst o,NodeDescriptor&n){const char*id=o["id"]|"";if(!validNodeId(id))return false;text(n.id,o["id"]);text(n.parentId,o["parent_id"]);if(n.parentId[0]&&!validNodeId(n.parentId))return false;text(n.type,o["type"]);if(strcmp(n.type,"proxmox")&&strcmp(n.type,"klipper")&&strcmp(n.type,"server"))return false;text(n.platform,o["platform"]);text(n.name,o["name"],n.id);text(n.address,o["address"]);text(n.status,o["status"],"unknown");JsonObjectConst summary=o["summary"];if(summary){auto&s=n.summary;s.available=true;s.cpu=number(summary["cpu_percent"]);s.memory=number(summary["memory_percent"]);s.temp=number(summary["temperature_c"]);s.progress=number(summary["progress_percent"]);text(s.printState,summary["print_state"]);text(s.status,summary["status"],n.status);s.generated=number(summary["generated_at"]);s.age=number(summary["age_s"]);double ttl=number(summary["ttl_s"]);if(isfinite(ttl)&&ttl>=5&&ttl<=900)s.ttl=ttl;double sensors=number(summary["sensors"]),guests=number(summary["guests"]);if(isfinite(sensors)&&sensors>=0&&sensors<=65535&&floor(sensors)==sensors)s.sensors=int32_t(sensors);if(isfinite(guests)&&guests>=0&&guests<=65535&&floor(guests)==guests)s.guests=int32_t(guests);}return true;}
bool parse(JsonDocument &doc,Snapshot &s){
  if(doc["schema"].as<int>()!=1||!doc["host"].is<JsonObject>()||!doc["sequence"].is<uint64_t>()||!isfinite(number(doc["generated_at"])))return false;
  new(&s)Snapshot{};s.valid=true;s.demo=doc["demo"]==true;s.sequence=doc["sequence"].as<uint64_t>();s.generated=number(doc["generated_at"]);s.received=millis();
  if(doc["node"].is<JsonObjectConst>()&&!descriptor(doc["node"].as<JsonObjectConst>(),s.node))return false;
  for(JsonObjectConst o:doc["nodes"].as<JsonArrayConst>()){NodeDescriptor n;if(!descriptor(o,n))continue;bool duplicate=false;for(int i=0;i<s.nNodes;i++)if(!strcmp(s.nodes[i].id,n.id))duplicate=true;if(duplicate)continue;if(s.nNodes>=MAX_NODES){s.truncated=true;break;}s.nodes[s.nNodes++]=n;}
  JsonObjectConst printer=doc["printer"];if(printer){auto&p=s.printer;p.present=true;text(p.id,printer["id"]);text(p.name,printer["name"]);text(p.host,printer["host"]);text(p.hostName,printer["host_name"]);text(p.klippyState,printer["klippy_state"]);text(p.state,printer["state"]);text(p.message,printer["message"]);text(p.filename,printer["filename"]);text(p.progressBasis,printer["progress_basis"]);text(p.etaBasis,printer["eta_basis"]);text(p.error,printer["error"]);p.progress=number(printer["progress_pct"]);p.printDuration=number(printer["print_duration_s"]);p.totalDuration=number(printer["total_duration_s"]);p.currentLayer=number(printer["current_layer"]);p.totalLayers=number(printer["total_layers"]);p.filament=number(printer["filament_used_mm"]);p.slicerTime=number(printer["slicer_estimated_time_s"]);p.remaining=number(printer["remaining_s"]);p.eta=number(printer["eta_at"]);p.fan=number(printer["fan_pct"]);p.updated=number(printer["updated_at"]);p.age=number(printer["age_s"]);double ttl=number(printer["ttl_s"]);p.ttl=isfinite(ttl)&&ttl>=5&&ttl<=900?ttl:15;if(printer["filament_detected"].is<bool>())p.filamentDetected=printer["filament_detected"].as<bool>()?1:0;
    for(JsonObjectConst o:printer["heaters"].as<JsonArrayConst>()){if(p.nHeaters>=MAX_HEATERS){s.truncated=true;break;}auto&h=p.heaters[p.nHeaters++];text(h.name,o["name"]);h.temp=number(o["temp_c"]);h.target=number(o["target_c"]);h.duty=number(o["duty_pct"]);}
    for(JsonObjectConst o:printer["temperatures"].as<JsonArrayConst>()){if(p.nTemps>=MAX_PRINTER_TEMPS){s.truncated=true;break;}auto&t=p.temperatures[p.nTemps++];text(t.name,o["name"]);t.temp=number(o["temp_c"]);}
  }
  JsonObjectConst h=doc["host"];text(s.host,h["name"],"Device");text(s.ip,h["ip"],"");if(deviceNodeType(s.node.type)&&!s.node.platform[0])text(s.node.platform,h["platform"]);
  if(!s.node.type[0]){strlcpy(s.node.type,"server",sizeof(s.node.type));strlcpy(s.node.name,s.host,sizeof(s.node.name));strlcpy(s.node.address,s.ip,sizeof(s.node.address));strlcpy(s.node.status,"unknown",sizeof(s.node.status));}
  JsonObjectConst platform=doc["platform"];text(s.osRelease,h["os_release"],platform["release"]|"");text(s.osVersion,h["os_version"],platform["version"]|"");text(s.architecture,h["architecture"],platform["architecture"]|"");text(s.uptimeScope,platform["uptime_scope"]);double count=number(h["cpu_count"]);if(!isfinite(count))count=number(platform["cpu_count"]);if(isfinite(count)&&count>0&&count<=65535)s.cpuCount=uint16_t(count);
  if(deviceNodeType(s.node.type)&&!s.node.platform[0])text(s.node.platform,h["os"],platform["os"]|"");JsonObjectConst battery=platform["battery"];s.batteryPercent=number(battery["percent"]);s.batteryRemaining=number(battery["seconds_left"]);if(battery["power_plugged"].is<bool>())s.batteryPlugged=battery["power_plugged"].as<bool>()?1:0;
  for(JsonObjectConst o:platform["interfaces"].as<JsonArrayConst>()){if(s.nInterfaces>=MAX_INTERFACES){s.truncated=true;break;}auto&n=s.interfaces[s.nInterfaces++];text(n.name,o["name"]);text(n.status,o["status"],"unknown");n.speed=number(o["speed_mbps"]);n.rx=number(o["rx_bps"]);n.tx=number(o["tx_bps"]);n.errorsIn=number(o["errors_in"]);n.errorsOut=number(o["errors_out"]);n.dropsIn=number(o["drops_in"]);n.dropsOut=number(o["drops_out"]);}
  s.uptime=number(h["uptime_s"]);s.cpu=number(h["cpu_pct"]);s.memUsed=number(h["mem_used_bytes"]);s.memTotal=number(h["mem_total_bytes"]);
  s.swapUsed=number(h["swap_used_bytes"]);s.swapTotal=number(h["swap_total_bytes"]);s.arc=number(h["arc_bytes"]);s.iowait=number(h["io_wait_pct"]);
  text(s.memoryBasis,h["memory_basis"]);text(s.memoryPressure,h["memory_pressure"]);s.memAvailable=number(h["mem_available_bytes"]);s.memApp=number(h["mem_app_bytes"]);s.memWired=number(h["mem_wired_bytes"]);s.memCompressed=number(h["mem_compressed_bytes"]);s.memCache=number(h["mem_cache_bytes"]);
  s.rx=number(h["net_rx_bps"]);s.tx=number(h["net_tx_bps"]);s.read=number(h["disk_read_bps"]);s.write=number(h["disk_write_bps"]);
  for(JsonVariantConst v:h["cpu_cores"].as<JsonArrayConst>()){if(s.nCores>=MAX_CORES){s.truncated=true;break;}s.cores[s.nCores++]=number(v);}
  for(int i=0;i<3;i++)s.load[i]=number(h["load"][i]);
  JsonObjectConst p=doc["power"];s.watts=number(p["package_w"]);s.temp=number(p["cpu_temp_c"]);s.mhz=number(p["cpu_mhz"]);s.busyMhz=number(p["busy_mhz"]);
  text(s.cpuPowerBasis,p["cpu_power_basis"]);
  for(JsonPairConst pair:p["cstate_pct"].as<JsonObjectConst>()){if(s.nCstates>=10){s.truncated=true;break;}strlcpy(s.cstateNames[s.nCstates],pair.key().c_str(),12);s.cstates[s.nCstates++]=number(pair.value());}
  for(JsonObjectConst o:doc["guests"].as<JsonArrayConst>()){
    if(s.nGuests>=MAX_GUESTS){s.truncated=true;break;}Guest &g=s.guests[s.nGuests++];g.id=o["id"].as<int>();text(g.name,o["name"]);text(g.type,o["type"]);text(g.status,o["status"]);
    g.cpu=number(o["cpu_pct"]);g.used=number(o["mem_used_bytes"]);g.total=number(o["mem_total_bytes"]);g.uptime=number(o["uptime_s"]);g.rx=number(o["net_rx_bps"]);g.tx=number(o["net_tx_bps"]);g.read=number(o["disk_read_bps"]);g.write=number(o["disk_write_bps"]);
    text(g.memoryBasis,o["memory_basis"],"proxmox");text(g.memError,o["mem_error"]);g.available=number(o["mem_available_bytes"]);g.cache=number(o["mem_cache_bytes"]);g.noncache=number(o["mem_noncache_used_bytes"]);g.assigned=number(o["mem_assigned_bytes"]);g.hostMem=number(o["mem_host_bytes"]);g.pveUsed=number(o["pve_mem_used_bytes"]);g.pveTotal=number(o["pve_mem_total_bytes"]);g.memUpdated=number(o["mem_updated_at"]);g.memAge=number(o["mem_age_s"]);
    text(g.memoryPressure,o["memory_pressure"]);g.app=number(o["mem_app_bytes"]);g.wired=number(o["mem_wired_bytes"]);g.compressed=number(o["mem_compressed_bytes"]);g.swapUsed=number(o["swap_used_bytes"]);g.swapTotal=number(o["swap_total_bytes"]);
  }
  for(JsonObjectConst o:doc["gpus"].as<JsonArrayConst>()){if(s.nGpus>=MAX_GPUS){s.truncated=true;break;}auto&g=s.gpus[s.nGpus++];text(g.id,o["id"]);text(g.name,o["name"],"GPU");text(g.vendor,o["vendor"]);text(g.kind,o["kind"],"unknown");text(g.owner,o["owner"],"unknown");text(g.driver,o["driver"]);text(g.status,o["status"],"inventory");text(g.utilizationKind,o["utilization_kind"],"gpu");text(g.error,o["error"]);g.utilization=number(o["utilization_pct"]);g.memUsed=number(o["mem_used_bytes"]);g.memTotal=number(o["mem_total_bytes"]);g.temp=number(o["temp_c"]);g.power=number(o["power_w"]);g.graphicsMhz=number(o["graphics_mhz"]);g.memoryMhz=number(o["memory_mhz"]);g.fan=number(o["fan_pct"]);g.updated=number(o["updated_at"]);g.age=number(o["age_s"]);}
  for(JsonObjectConst o:doc["storage"].as<JsonArrayConst>()){if(s.nPools>=MAX_STORAGE){s.truncated=true;break;}Pool &v=s.pools[s.nPools++];text(v.id,o["id"]);text(v.name,o["name"]);text(v.status,o["status"]);v.used=number(o["used_bytes"]);v.total=number(o["total_bytes"]);}
  for(JsonObjectConst o:doc["disks"].as<JsonArrayConst>()){if(s.nDisks>=MAX_DISKS){s.truncated=true;break;}Disk &d=s.disks[s.nDisks++];text(d.name,o["name"]);text(d.model,o["model"]);text(d.health,o["health"],"unknown");text(d.status,o["status"],"unknown");d.temp=number(o["temp_c"]);d.read=number(o["read_bps"]);d.write=number(o["write_bps"]);d.wear=number(o["wear_pct"]);d.mediaErrors=number(o["media_errors"]);d.powerHours=number(o["power_on_hours"]);d.spare=number(o["spare_pct"]);d.reallocated=number(o["reallocated_sectors"]);d.pending=number(o["pending_sectors"]);text(d.zfsStatus,o["zfs_status"]);d.zfsReadErrors=number(o["read_errors"]);d.zfsWriteErrors=number(o["write_errors"]);d.zfsChecksumErrors=number(o["checksum_errors"]);}
  for(JsonObjectConst o:doc["sensors"].as<JsonArrayConst>()){if(s.nSensors>=MAX_SENSORS){s.truncated=true;break;}Sensor &v=s.sensors[s.nSensors++];text(v.id,o["id"]);text(v.name,o["name"]);text(v.chip,o["chip"]);text(v.kind,o["kind"]);text(v.unit,o["unit"]);v.value=number(o["value"]);v.crit=number(o["crit"]);v.high=number(o["high"]);}
  for(JsonObjectConst o:doc["alerts"].as<JsonArrayConst>()){if(s.nAlerts>=MAX_ALERTS){s.truncated=true;break;}Alert &a=s.alerts[s.nAlerts++];text(a.id,o["id"]);text(a.message,o["message"]);text(a.severity,o["severity"]);}
  for(JsonPairConst pair:doc["sources"].as<JsonObjectConst>()){if(s.nSources>=MAX_SOURCES){s.truncated=true;break;}Source &source=s.sources[s.nSources++];strlcpy(source.name,pair.key().c_str(),sizeof(source.name));JsonObjectConst o=pair.value().as<JsonObjectConst>();source.ok=o["ok"]==true;source.enabled=o["enabled"].isNull()||o["enabled"]==true;source.updated=number(o["updated_at"]);source.age=number(o["age_s"]);text(source.error,o["error"]);}
  JsonObjectConst faults=doc["faults"];s.faultLookbackDays=faults["lookback_days"]|7;s.segfaults24h=number(faults["segfault_count_24h"]);s.faultEvents24h=number(faults["event_count_24h"]);s.lastFaultAt=number(faults["last_event_at"]);
  for(JsonObjectConst o:faults["events"].as<JsonArrayConst>()){if(s.nFaults>=MAX_FAULTS){s.truncated=true;break;}Fault &f=s.faults[s.nFaults++];text(f.id,o["id"]);text(f.kind,o["kind"]);text(f.message,o["message"]);f.timestamp=number(o["timestamp"]);}
  if(doc["limits"]["truncated"]==true)s.truncated=true;
  for(JsonPairConst pair:doc["limits"]["truncated"].as<JsonObjectConst>())if(number(pair.value())>0)s.truncated=true;
  // Prioritize thermal readings, retaining original order within each chip.
  auto kindRank=[](const char *kind){return !strcmp(kind,"temperature")?0:!strcmp(kind,"fan")?1:!strcmp(kind,"voltage")?2:!strcmp(kind,"power")?3:!strcmp(kind,"current")?4:5;};
  auto before=[&](const Sensor&a,const Sensor&b){int rank=kindRank(a.kind)-kindRank(b.kind);return rank?rank<0:strcmp(a.chip,b.chip)<0;};
  for(int i=1;i<s.nSensors;i++){Sensor current=s.sensors[i];int j=i;while(j>0&&before(current,s.sensors[j-1])){s.sensors[j]=s.sensors[j-1];j--;}s.sensors[j]=current;}
  return true;
}
String htmlEscape(const String &s){String out;out.reserve(s.length()+24);for(size_t i=0;i<s.length();i++){switch(s[i]){case '&':out+="&amp;";break;case '<':out+="&lt;";break;case '>':out+="&gt;";break;case '"':out+="&quot;";break;case '\'':out+="&#39;";break;default:out+=s[i];}}return out;}
String setupPage(const String &error=""){
  String h=F("<!doctype html><html><head><meta name='viewport' content='width=device-width,initial-scale=1'><title>Glimdock setup</title><style>body{margin:0;background:#080f18;color:#e8f0fa;font:16px system-ui}main{max-width:460px;padding:24px;margin:auto}h1{display:flex;align-items:center;gap:10px;font-size:30px;color:#e8f0fa;letter-spacing:-1px}h1 svg{flex:none}h1 .dot{color:#a991ff}label{display:block;margin:18px 0 6px}input,textarea,button{box-sizing:border-box;width:100%;padding:13px;border:1px solid #2a4059;border-radius:10px;background:#121f2f;color:#e8f0fa;font:inherit}button{background:#54d9f2;color:#080f18;font-weight:700;margin-top:24px}p{color:#9bafc8;line-height:1.5}.error{color:#ff827e}</style></head><body><main><h1>");h+=glimdock::PORTAL_LOGOTYPE;h+=F("</h1><p>Connect your desk display. Use the dedicated display token issued by your collector.</p>");
  if(error.length())h+="<p class='error'>"+htmlEscape(error)+"</p>";
  h+="<form method='post' action='/save'><label>Wi-Fi name</label><input name='ssid' maxlength='32' required value='"+htmlEscape(cfg.ssid)+"'><label>Wi-Fi password</label><input name='password' type='password' maxlength='64' autocomplete='new-password' placeholder='Leave blank to retain current password'><label>Snapshot endpoint</label><input name='endpoint' maxlength='240' required value='"+htmlEscape(cfg.endpoint)+"'><label>Display Bearer token</label><input name='token' type='password' maxlength='192' required autocomplete='new-password' placeholder='Paste the display token'><label>Setup token (optional; separate configuration access)</label><input name='setup_token' type='password' maxlength='192' autocomplete='new-password' placeholder='Blank retains token for the same endpoint'><label>HTTPS CA certificate (optional for HTTP)</label><textarea name='ca' rows='4' maxlength='4096' placeholder='-----BEGIN CERTIFICATE-----'>"+htmlEscape(cfg.ca)+"</textarea><button>Save &amp; connect</button></form><p>HTTP is intended for a trusted private LAN. HTTPS requires a CA certificate; insecure TLS fallback is disabled. Credentials are stored only on this display.</p></main></body></html>";
  return h;
}
glimdock::PairingSettings pairingSettings(const Settings&s){return {s.ssid.c_str(),s.password.c_str(),s.endpoint.c_str(),s.token.c_str(),s.setupToken.c_str(),s.ca.c_str()};}
bool endpointValid(const String &u){return glimdock::collectorEndpointValid(u.c_str());}
bool saveSettings(const Settings&s,bool onlyIfUnpaired=false){Preferences p;if(!p.begin("homelab",false))return false;if(onlyIfUnpaired&&p.isKey("ssid")){p.end();return false;}p.putString("password",s.password);p.putString("endpoint",s.endpoint);p.putString("token",s.token);p.putString("setup",s.setupToken);p.putString("ca",s.ca);bool ok=p.isKey("password")&&p.isKey("endpoint")&&p.isKey("token")&&p.isKey("setup")&&p.isKey("ca")&&p.getString("password")==s.password&&p.getString("endpoint")==s.endpoint&&p.getString("token")==s.token&&p.getString("setup")==s.setupToken&&p.getString("ca")==s.ca;
  // SSID commits a complete settings set; a failed first save remains unpaired.
  if(ok){p.putString("ssid",s.ssid);ok=p.isKey("ssid")&&p.getString("ssid")==s.ssid;}p.end();return ok;}
void publishConnection(const char*message="",bool saved=false){xSemaphoreTake(dataMutex,portMAX_DELAY);connectionPublic.available=true;connectionPublic.saved=saved;strlcpy(connectionPublic.ssid,cfg.ssid.c_str(),sizeof(connectionPublic.ssid));strlcpy(connectionPublic.endpoint,cfg.endpoint.c_str(),sizeof(connectionPublic.endpoint));connectionPublic.passwordSaved=cfg.password.length();connectionPublic.displayTokenSaved=cfg.token.length();connectionPublic.setupTokenSaved=cfg.setupToken.length();connectionPublic.caSaved=cfg.ca.length();connectionPublic.busy=false;connectionPublic.saved=saved;strlcpy(connectionPublic.message,message,sizeof(connectionPublic.message));connectionPublic.revision++;networkState.revision++;xSemaphoreGive(dataMutex);}
void connectionFailure(const char*message){xSemaphoreTake(dataMutex,portMAX_DELAY);connectionPublic.busy=false;connectionPublic.saved=false;strlcpy(connectionPublic.message,message,sizeof(connectionPublic.message));connectionPublic.revision++;networkState.revision++;xSemaphoreGive(dataMutex);}
void applyConnection(){ConnectionUpdate update;xSemaphoreTake(dataMutex,portMAX_DELAY);bool pending=connectionPending;if(pending){update=pendingConnection;pendingConnection=ConnectionUpdate{};connectionPending=false;}xSemaphoreGive(dataMutex);if(!pending)return;Settings next=cfg;next.ssid=update.ssid;next.ssid.trim();next.endpoint=update.endpoint;next.endpoint.trim();bool sameEndpoint=next.endpoint==cfg.endpoint;next.password=update.clearPassword?String(""):update.password[0]?String(update.password):next.ssid==cfg.ssid?cfg.password:String("");next.token=update.displayToken[0]?String(update.displayToken):sameEndpoint?cfg.token:String("");next.setupToken=update.setupToken[0]?String(update.setupToken):sameEndpoint?cfg.setupToken:String("");next.token.trim();next.setupToken.trim();const char*error=nullptr;
  if(next.ssid.isEmpty()||next.ssid.length()>32)error="Wi-Fi name must be 1-32 bytes.";else if(next.password.length()>64||(next.password.length()>0&&next.password.length()<8))error="Wi-Fi password needs 8-64 characters, or clear it for an open network.";else if(!endpointValid(next.endpoint))error="Enter a valid HTTP or HTTPS snapshot endpoint.";else if(next.token.isEmpty()||next.token.length()>192||next.token.indexOf('\n')>=0||next.token.indexOf('\r')>=0)error="Enter a display token for the new collector endpoint.";else if(next.setupToken.length()>192||next.setupToken.indexOf('\n')>=0||next.setupToken.indexOf('\r')>=0)error="Setup token must be at most 192 characters.";else if(next.endpoint.startsWith("https://")&&next.ca.indexOf("-----BEGIN CERTIFICATE-----")<0)error="HTTPS needs a saved CA certificate. Use advanced browser setup.";if(error){connectionFailure(error);return;}if(!saveSettings(next)){connectionFailure("Settings did not verify; please retry.");return;}cfg=next;
  xSemaphoreTake(dataMutex,portMAX_DELAY);selectionGeneration++;if(!sameEndpoint){requestedNode[0]=0;rememberedNode[0]=0;restoreChecked=true;}NodeDescriptor selected=sameEndpoint?publishedSnapshot->node:NodeDescriptor{};clearForNode(*publishedSnapshot,selected);networkState.configured=true;networkState.loading=true;forceFetch=true;forceOperations=true;operationsNetwork.connected=false;strlcpy(operationsNetwork.message,"Collector connection changed; loading agents...",sizeof(operationsNetwork.message));operationsNetwork.revision++;if(publishedOperations)new(publishedOperations)ops::Snapshot{};configurationPublic=NodeConfiguration{};xSemaphoreGive(dataMutex);
  defaultPairingPending=false;if(portalActive){portal.stop();dns.stop();WiFi.softAPdisconnect(true);portalActive=false;}WiFi.disconnect();WiFi.mode(WIFI_STA);WiFi.begin(cfg.ssid.c_str(),cfg.password.c_str());recovery.reset(millis(),false);publishConnection("Settings saved. Reconnecting...",true);status("Settings saved; reconnecting");
}
void setupPortal(){
  if(portalActive)return;
  if(!HOMELAB_SETUP_PORTAL){status("Not configured. Use Configure on this display.");return;}
  portalActive=true;char pass[16];snprintf(pass,sizeof(pass),"%08lx%04lx",(unsigned long)esp_random(),(unsigned long)(esp_random()&0xffff));
  WiFi.mode(WIFI_AP_STA);WiFi.softAP(glimdock::SETUP_SSID,pass);dns.start(53,"*",WiFi.softAPIP());
  xSemaphoreTake(dataMutex,portMAX_DELAY);strlcpy(networkState.apPassword,pass,sizeof(networkState.apPassword));xSemaphoreGive(dataMutex);
  portal.on("/",HTTP_GET,[]{portal.send(200,"text/html",setupPage());});
  portal.on("/save",HTTP_POST,[]{
    String ssid=portal.arg("ssid"),password=portal.arg("password"),endpoint=portal.arg("endpoint"),token=portal.arg("token"),ca=portal.arg("ca");ssid.trim();endpoint.trim();token.trim();
    if(password.isEmpty()&&ssid==cfg.ssid)password=cfg.password;
    String error;
    if(ssid.isEmpty()||ssid.length()>32)error="Enter a Wi-Fi name (1-32 bytes).";
    else if(password.length()>64||(password.length()>0&&password.length()<8))error="Wi-Fi password must be 8-64 characters, or blank for an open network.";
    else if(!endpointValid(endpoint))error="Use a valid HTTP or HTTPS endpoint without embedded credentials.";
    else if(token.isEmpty()||token.length()>192||token.indexOf('\n')>=0||token.indexOf('\r')>=0)error="Enter the dedicated display token (up to 192 characters).";
    else if(ca.length()>4096||(endpoint.startsWith("https://")&&ca.indexOf("-----BEGIN CERTIFICATE-----")<0))error="HTTPS requires a PEM CA certificate.";
    if(error.length()){portal.send(400,"text/html",setupPage(error));return;}
    String setupToken=portal.arg("setup_token");setupToken.trim();if(setupToken.isEmpty()&&endpoint==cfg.endpoint)setupToken=cfg.setupToken;if(setupToken.length()>192||setupToken.indexOf('\n')>=0||setupToken.indexOf('\r')>=0){portal.send(400,"text/html",setupPage("Setup token must be at most 192 characters."));return;}
    Settings next;next.ssid=ssid;next.password=password;next.endpoint=endpoint;next.token=token;next.setupToken=setupToken;next.ca=ca;bool ok=saveSettings(next);
    if(!ok){portal.send(500,"text/html",setupPage("Device settings did not verify. Please try saving again."));return;}defaultPairingPending=false;
    portal.send(200,"text/html","<html><meta name='viewport' content='width=device-width,initial-scale=1'><body style='font:18px system-ui;background:#080f18;color:#e8f0fa;padding:32px'><h1>Settings saved</h1><p>The display will restart and connect. Its screen will report Wi-Fi or collector errors.</p></body></html>");restartAt=millis()+1200;
  });
  portal.onNotFound([]{portal.sendHeader("Location","http://192.168.4.1/",true);portal.send(302,"text/plain","");});portal.begin();status("Open 192.168.4.1 to configure");
}
String nodeEndpoint(const char*id){
  // The snapshot API accepts only its selection query; configuration stores a base URL.
  String endpoint=cfg.endpoint;int q=endpoint.indexOf('?'),fragment=endpoint.indexOf('#');int cut=q<0?fragment:fragment<0?q:min(q,fragment);if(cut>=0)endpoint=endpoint.substring(0,cut);
  if(id[0]){char encoded[192];if(!encodeNodeId(id,encoded,sizeof(encoded)))return "";endpoint+="?node=";endpoint+=encoded;}return endpoint;
}
String configEndpoint(){String base=nodeEndpoint("");const char*suffix="/api/v1/snapshot";if(!base.endsWith(suffix))return "";return base.substring(0,base.length()-strlen(suffix))+"/api/v1/config";}
void configStatus(const char*message){xSemaphoreTake(dataMutex,portMAX_DELAY);configurationPublic.busy=false;configurationPublic.applying=false;configurationPublic.saved=false;strlcpy(configurationPublic.message,message,sizeof(configurationPublic.message));configurationPublic.revision++;networkState.revision++;xSemaphoreGive(dataMutex);}
bool parseConfiguration(JsonObjectConst o,NodeConfiguration&out){
  const char*version=o["version"]|"";
  if(o["schema"].as<int>()!=1||strlen(version)!=64||!o["nodes"].is<JsonArrayConst>())return false;
  for(size_t i=0;i<64;i++)if(!((version[i]>='0'&&version[i]<='9')||(version[i]>='a'&&version[i]<='f')))return false;
  out=NodeConfiguration{};out.available=true;strlcpy(out.version,version,sizeof(out.version));
  auto local=o["local_node"].as<JsonObjectConst>();text(out.localId,local["id"]);text(out.localName,local["name"]);text(out.localAddress,local["address"]);text(out.localType,local["type"],"server");text(out.localPlatform,local["platform"]);out.localEnabled=local["enabled"]==true;
  for(JsonObjectConst item:o["nodes"].as<JsonArrayConst>()){
    if(out.count>=MAX_CONFIG_NODES)return false;
    auto&n=out.nodes[out.count++];text(n.id,item["id"]);text(n.parentId,item["parent_id"]);text(n.type,item["type"]);text(n.platform,item["platform"]);text(n.origin,item["origin"]);
    if(!strcmp(n.type,"server")||!strcmp(n.type,"proxmox")){
      bool host=!strcmp(n.origin,"host")||!strcmp(n.origin,"local");bool server=!strcmp(n.type,"server");
      strlcpy(n.type,host?(server?"local-server":"local-proxmox"):!strcmp(n.origin,"agent")&&server?"server-agent":server?"server-feed":"proxmox-feed",sizeof(n.type));
    }
    text(n.name,item["name"]);text(n.url,item["url"]);
    if(!validNodeId(n.id)||(n.parentId[0]&&!validNodeId(n.parentId))||(!localNodeType(n.type)&&!agentNodeType(n.type)&&strcmp(n.type,"klipper")&&strcmp(n.type,"proxmox-feed")&&strcmp(n.type,"server-feed")))return false;
    for(int i=0;i<out.count-1;i++)if(!strcmp(out.nodes[i].id,n.id))return false;
    n.poll=number(item["poll_interval_s"]);n.timeout=number(item["timeout_s"]);n.ttl=number(item["ttl_s"]);
    if(agentNodeType(n.type)&&!isfinite(n.timeout))n.timeout=3;
    n.enabled=item["enabled"]!=false;n.registered=item["registered"]==true;n.hasSecret=item["has_secret"]==true;
  }
  return activeConfiguredNodes(out)<=MAX_NODES&&activeConfiguredRoots(out)<=4;
}
void manageNodes(){uint8_t action;NodeConfigDraft draft;char version[65],id[64];xSemaphoreTake(dataMutex,portMAX_DELAY);action=configPending;if(action){draft=pendingNode;strlcpy(version,pendingVersion,sizeof(version));strlcpy(id,pendingDeleteId,sizeof(id));pendingNode=NodeConfigDraft{};pendingVersion[0]=0;pendingDeleteId[0]=0;configPending=0;}xSemaphoreGive(dataMutex);if(!action)return;
  if(WiFi.status()!=WL_CONNECTED){configStatus("Connect Wi-Fi before managing collector nodes.");return;}if(cfg.setupToken.isEmpty()){configStatus("Pair the separate setup token in Wi-Fi & collector settings.");return;}String endpoint=configEndpoint();if(endpoint.isEmpty()){configStatus("Management needs a collector /api/v1/snapshot endpoint.");return;}WiFiClient plain;WiFiClientSecure secure;HTTPClient http;bool tls=endpoint.startsWith("https://");if(tls){if(cfg.ca.isEmpty()){configStatus("HTTPS needs a CA certificate in browser setup.");return;}secure.setCACert(cfg.ca.c_str());secure.setHandshakeTimeout(8);}http.setConnectTimeout(2500);http.setTimeout(3500);http.setReuse(false);http.setFollowRedirects(HTTPC_DISABLE_FOLLOW_REDIRECTS);if(!(tls?http.begin(secure,endpoint):http.begin(plain,endpoint))){configStatus("Could not open collector settings.");return;}configureHttp(http);http.addHeader("Authorization","Bearer "+cfg.setupToken);http.addHeader("Accept","application/json");int code;
  if(action==1)code=http.GET();else{PsramAllocator allocator;JsonDocument request(&allocator);request["action"]=action==2?"upsert":"delete";request["version"]=version;if(action==3)request["id"]=id;else{auto node=request["node"].to<JsonObject>();node["id"]=draft.node.id;node["parent_id"]=draft.node.parentId;node["type"]=agentNodeType(draft.node.type)?"server":draft.node.type;node["name"]=draft.node.name;node["enabled"]=draft.node.enabled;if(agentNodeType(draft.node.type))node["origin"]="agent";if(localNodeType(draft.node.type)){if(!deviceNodeType(draft.node.type))node["platform"]="linux";else if(draft.node.platform[0])node["platform"]=draft.node.platform;}else if(deviceNodeType(draft.node.type))node["platform"]=draft.node.platform;if(agentNodeType(draft.node.type)){node["poll_interval_s"]=draft.node.poll;node["ttl_s"]=draft.node.ttl;}else if(!localNodeType(draft.node.type)){node["url"]=draft.node.url;node["poll_interval_s"]=draft.node.poll;node["timeout_s"]=draft.node.timeout;node["ttl_s"]=draft.node.ttl;if(draft.secret[0])node["secret"]=draft.secret;if(draft.clearSecret)node["clear_secret"]=true;}}String payload;if(request.overflowed()||measureJson(request)>4096){http.end();configStatus("Node settings exceed the request limit.");return;}serializeJson(request,payload);http.addHeader("Content-Type","application/json");code=http.POST(payload);}
  recordHttpCode(code);if(http.getSize()>MAX_CONFIG_JSON){http.end();configStatus("Collector settings response is too large.");return;}BoundedBody response(MAX_CONFIG_JSON);bool complete=readResponse(http,response);http.end();if(code<0||!complete||response.overflow||!response.used){configStatus("Collector settings service is unreachable.");return;}PsramAllocator allocator;JsonDocument doc(&allocator);auto error=deserializeJson(doc,body,response.used,DeserializationOption::NestingLimit(8));if(error||doc.overflowed()){configStatus("Collector returned invalid settings data.");return;}if(code!=200&&code!=202){if(code==401||code==403)configStatus("Setup token rejected. Pair the separate configuration token.");else if(code==409){configStatus("Settings changed elsewhere. Refresh before saving again.");xSemaphoreTake(dataMutex,portMAX_DELAY);configPending=1;configurationPublic.busy=true;xSemaphoreGive(dataMutex);}else{const char*message=doc["error"].is<const char*>()?doc["error"].as<const char*>():code==503?"Collector settings temporarily unavailable.":"Node settings were rejected.";configStatus(message);}return;}NodeConfiguration next;if(!parseConfiguration(action==1?doc.as<JsonObjectConst>():doc["config"].as<JsonObjectConst>(),next)){configStatus("Unsupported collector settings schema.");return;}next.applying=code==202;next.saved=code==202;strlcpy(next.message,next.applying?"Saved. Collector is applying node settings...":"",sizeof(next.message));xSemaphoreTake(dataMutex,portMAX_DELAY);next.revision=configurationPublic.revision+1;configurationPublic=next;networkState.revision++;if(next.applying){NodeDescriptor selected=configuredRegistry(*publishedSnapshot,next,requestedNode);bool retained=selected.id[0];if(!retained){requestedNode[0]=0;selectionDirty=true;}selectionGeneration++;clearForNode(*publishedSnapshot,selected);networkState.loading=publishedSnapshot->nNodes>0;strlcpy(networkState.message,publishedSnapshot->nNodes?"Applying node settings...":"No nodes configured; open Settings",sizeof(networkState.message));forceFetch=true;}xSemaphoreGive(dataMutex);
}
void chooseLocked(const NodeDescriptor&node){strlcpy(requestedNode,node.id,sizeof(requestedNode));selectionGeneration++;clearForNode(*publishedSnapshot,node);networkState.loading=true;strlcpy(networkState.message,"Loading selected node",sizeof(networkState.message));networkState.revision++;forceFetch=true;selectionDirty=true;}
void defaultAfterMissing(uint32_t generation){xSemaphoreTake(dataMutex,portMAX_DELAY);if(generation==selectionGeneration){requestedNode[0]=0;selectionGeneration++;NodeDescriptor unknown;clearForNode(*publishedSnapshot,unknown);networkState.loading=true;strlcpy(networkState.message,"Node removed; loading default",sizeof(networkState.message));networkState.revision++;forceFetch=true;selectionDirty=true;}xSemaphoreGive(dataMutex);}
void persistSelection(){char id[64];uint32_t generation;uint32_t now=millis();xSemaphoreTake(dataMutex,portMAX_DELAY);bool dirty=selectionDirty;generation=selectionGeneration;strlcpy(id,requestedNode,sizeof(id));xSemaphoreGive(dataMutex);if(!dirty||now-lastSelectionPersist<1000)return;lastSelectionPersist=now;Preferences p;bool ok=p.begin("homelab",false);if(ok){p.putString("node",id);ok=p.isKey("node")&&p.getString("node")==id;p.end();}xSemaphoreTake(dataMutex,portMAX_DELAY);if(ok&&generation==selectionGeneration)selectionDirty=false;xSemaphoreGive(dataMutex);if(!ok)Serial.println("Node preference could not be verified");}
bool fetch(){
  char nodeId[64];uint32_t generation;xSemaphoreTake(dataMutex,portMAX_DELAY);strlcpy(nodeId,requestedNode,sizeof(nodeId));generation=selectionGeneration;xSemaphoreGive(dataMutex);String endpoint=nodeEndpoint(nodeId);
  WiFiClient plain;WiFiClientSecure secure;HTTPClient http;bool tls=cfg.endpoint.startsWith("https://");
  if(tls&&cfg.ca.isEmpty()){status("HTTPS needs a CA certificate",generation);return false;}
  if(tls){secure.setCACert(cfg.ca.c_str());secure.setHandshakeTimeout(8);}
  http.setConnectTimeout(2500);http.setTimeout(3500);http.setReuse(false);http.setFollowRedirects(HTTPC_DISABLE_FOLLOW_REDIRECTS);
  bool begun=endpoint.length()&&(tls?http.begin(secure,endpoint):http.begin(plain,endpoint));
  if(!begun){status("Invalid collector endpoint",generation);return false;}
  configureHttp(http);http.addHeader("Authorization","Bearer "+cfg.token);http.addHeader("Accept","application/json");int code=http.GET();recordHttpCode(code);
  if(code!=200){http.end();if(code==404&&nodeId[0])defaultAfterMissing(generation);else if(code==404){xSemaphoreTake(dataMutex,portMAX_DELAY);if(generation==selectionGeneration){new(publishedSnapshot)Snapshot{};networkState.loading=false;if(configurationPublic.applying){configurationPublic.applying=false;strlcpy(configurationPublic.message,"Node settings saved. No nodes configured.",sizeof(configurationPublic.message));configurationPublic.revision++;}}xSemaphoreGive(dataMutex);status("No nodes configured; open Settings",generation);}else if(code==401||code==403)status("Display token rejected",generation);else if(code<0)status("Collector unreachable",generation);else{char msg[80];snprintf(msg,sizeof(msg),"Collector HTTP %d",code);status(msg,generation);}return false;}
  if(http.getSize()>int(MAX_JSON)){http.end();status("Snapshot exceeds 48 KiB",generation);return false;}
  BoundedBody sink;bool complete=readResponse(http,sink);http.end();if(!complete||sink.overflow||sink.used==0){status(sink.overflow?"Snapshot exceeds 48 KiB":"Incomplete snapshot response",generation);return false;}
  PsramAllocator allocator;JsonDocument doc(&allocator);DeserializationError error=deserializeJson(doc,body,sink.used,DeserializationOption::NestingLimit(12));if(error||doc.overflowed()){status("Invalid or oversized JSON snapshot",generation);return false;}if(!parse(doc,*working)){status("Unsupported snapshot schema",generation);return false;}
  xSemaphoreTake(dataMutex,portMAX_DELAY);
  if(!nodeReplyMatches(*working,nodeId,generation,selectionGeneration)){bool wrongNode=generation==selectionGeneration;xSemaphoreGive(dataMutex);if(wrongNode)defaultAfterMissing(generation);return false;}
  if(!restoreChecked){restoreChecked=true;if(rememberedNode[0]&&strcmp(rememberedNode,working->node.id)){int restore=nodeIndexForId(*working,rememberedNode);if(restore>=0){publishedSnapshot->nNodes=working->nNodes;memcpy(publishedSnapshot->nodes,working->nodes,sizeof(working->nodes));chooseLocked(working->nodes[restore]);xSemaphoreGive(dataMutex);return false;}}}
  if(publishedSnapshot->valid&&!strcmp(publishedSnapshot->node.id,working->node.id)&&publishedSnapshot->sequence==working->sequence)working->received=publishedSnapshot->received;
  memcpy(publishedSnapshot,working,sizeof(Snapshot));networkState.loading=false;settleNodeConfiguration(configurationPublic);if(!requestedNode[0]&&validNodeId(working->node.id)){strlcpy(requestedNode,working->node.id,sizeof(requestedNode));if(strcmp(rememberedNode,requestedNode))selectionDirty=true;}xSemaphoreGive(dataMutex);status("Connected",generation);
  if(glimdock::shouldPreserveDefaultPairing(defaultPairingPending,false,true,pairingSettings(cfg))){defaultPairingPending=false;bool saved=saveSettings(cfg,true);if(saved){publishConnection("Pairing saved for firmware updates.",true);Serial.println("Collector pairing verified in NVS for firmware updates");}else{publishConnection("Pairing could not be saved; save it in Settings before updating firmware.");Serial.println("Collector pairing did not verify in NVS");}}
  static bool loggedSnapshot=false;static uint32_t lastSnapshotLog=0;static char loggedNode[64]{};uint32_t now=millis();
  if(!loggedSnapshot||strcmp(loggedNode,working->node.id)||now-lastSnapshotLog>=60000){unsigned servers=0;for(int i=0;i<working->nNodes;i++)if(deviceNodeType(working->nodes[i].type))servers++;Serial.printf("Snapshot received: sequence %llu, guests %u, disks %u, sensors %u, GPUs %u, node_type %s, printer %s, nodes %u, server_nodes %u\n",(unsigned long long)working->sequence,unsigned(working->nGuests),unsigned(working->nDisks),unsigned(working->nSensors),unsigned(working->nGpus),working->node.type,working->printer.present?"yes":"no",unsigned(working->nNodes),servers);strlcpy(loggedNode,working->node.id,sizeof(loggedNode));lastSnapshotLog=now;loggedSnapshot=true;}return true;
}
void operationsStatus(const char*message,bool connected){xSemaphoreTake(dataMutex,portMAX_DELAY);operationsNetwork.connected=connected;strlcpy(operationsNetwork.message,message,sizeof(operationsNetwork.message));operationsNetwork.revision++;xSemaphoreGive(dataMutex);}
void chatStatus(uint32_t generation,uint16_t code,const char*message){xSemaphoreTake(dataMutex,portMAX_DELAY);if(generation==chatState.generation){chatState.loading=false;chatState.status=code;chatState.connected=code!=0;strlcpy(chatState.message,message,sizeof(chatState.message));chatState.revision++;}xSemaphoreGive(dataMutex);}
bool fetchChat(){
  xSemaphoreTake(dataMutex,portMAX_DELAY);bool active=chatState.active;uint32_t generation=chatState.generation;char system[65],id[65];strlcpy(system,chatSystem,sizeof(system));strlcpy(id,chatId,sizeof(id));bool card=chatCard;xSemaphoreGive(dataMutex);
  if(!active)return true;char path[200];if(!agentchat::requestPath(path,sizeof(path),system,card,id)){chatStatus(generation,0,"Invalid card or session.");return false;}
  String endpoint=nodeEndpoint("");const char*suffix="/api/v1/snapshot";if(!endpoint.endsWith(suffix)){chatStatus(generation,0,"Chat needs a central collector endpoint.");return false;}endpoint=endpoint.substring(0,endpoint.length()-strlen(suffix))+path;
  WiFiClient plain;WiFiClientSecure secure;HTTPClient http;bool tls=endpoint.startsWith("https://");if(tls){if(cfg.ca.isEmpty()){chatStatus(generation,0,"Chat over HTTPS needs the saved CA certificate.");return false;}secure.setCACert(cfg.ca.c_str());secure.setHandshakeTimeout(4);}
  http.setConnectTimeout(1200);http.setTimeout(2000);http.setReuse(false);http.setFollowRedirects(HTTPC_DISABLE_FOLLOW_REDIRECTS);
  if(!(tls?http.begin(secure,endpoint):http.begin(plain,endpoint))){chatStatus(generation,0,"Could not open the chat endpoint.");return false;}configureHttp(http);http.addHeader("Authorization","Bearer "+cfg.token);http.addHeader("Accept","application/json");int code=http.GET();recordHttpCode(code);
  if(code!=200){http.end();chatStatus(generation,code>0?uint16_t(code):0,code==404?"Conversation not loaded yet. It appears after the next Kordlet poll.":code==401||code==403?"Collector display key rejected for chat.":code==503?"No Kordlet source is configured in the collector.":"Chat unreachable.");return false;}
  if(http.getSize()>int(agentchat::MAX_JSON)){http.end();chatStatus(generation,200,"Chat response is too large.");return false;}
  BoundedBody sink(agentchat::MAX_JSON);bool complete=readResponse(http,sink);http.end();if(!complete||sink.overflow||!sink.used){chatStatus(generation,200,"Invalid or oversized chat response.");return false;}
  PsramAllocator allocator;JsonDocument doc(&allocator);auto error=deserializeJson(doc,body,sink.used,DeserializationOption::NestingLimit(8));if(error||doc.overflowed()||!agentchat::parse(doc,*workingChat,system,card,id)){chatStatus(generation,200,"Unsupported chat response.");return false;}
  xSemaphoreTake(dataMutex,portMAX_DELAY);if(generation==chatState.generation&&chatState.active){memcpy(publishedChat,workingChat,sizeof(*publishedChat));chatState.loading=false;chatState.connected=true;chatState.status=200;chatState.message[0]=0;chatState.revision++;}xSemaphoreGive(dataMutex);return true;
}
bool fetchOperations(){
  String endpoint=nodeEndpoint("");const char*suffix="/api/v1/snapshot";if(!endpoint.endsWith(suffix)){operationsStatus("Agents need a central collector /api/v1/snapshot endpoint.",false);return false;}endpoint=endpoint.substring(0,endpoint.length()-strlen(suffix))+"/api/v1/agent-operations";
  WiFiClient plain;WiFiClientSecure secure;HTTPClient http;bool tls=endpoint.startsWith("https://");if(tls){if(cfg.ca.isEmpty()){operationsStatus("Agents HTTPS needs the saved CA certificate.",false);return false;}secure.setCACert(cfg.ca.c_str());secure.setHandshakeTimeout(4);}
  http.setConnectTimeout(1200);http.setTimeout(2000);http.setReuse(false);http.setFollowRedirects(HTTPC_DISABLE_FOLLOW_REDIRECTS);
  if(!(tls?http.begin(secure,endpoint):http.begin(plain,endpoint))){operationsStatus("Could not open agent operations endpoint.",false);return false;}configureHttp(http);http.addHeader("Authorization","Bearer "+cfg.token);http.addHeader("Accept","application/json");int code=http.GET();recordHttpCode(code);
  if(code!=200){http.end();operationsStatus(code==401||code==403?"Collector display key rejected for agents.":code==404||code==503?"Agent source unavailable. Configure agent_operations in the collector.":"Agent operations feed unreachable.",false);return false;}
  if(http.getSize()>int(MAX_JSON)){http.end();operationsStatus("Agent response exceeds 48 KiB.",false);return false;}
  BoundedBody sink;bool complete=readResponse(http,sink);http.end();if(!complete||sink.overflow||!sink.used){operationsStatus("Invalid or oversized agent response.",false);return false;}
  PsramAllocator allocator;JsonDocument doc(&allocator);auto error=deserializeJson(doc,body,sink.used,DeserializationOption::NestingLimit(12));if(error||doc.overflowed()||!ops_json::parse(doc,*workingOperations)){operationsStatus("Unsupported agent operations schema.",false);return false;}
  xSemaphoreTake(dataMutex,portMAX_DELAY);if(publishedOperations->valid&&publishedOperations->sequence==workingOperations->sequence&&publishedOperations->generated==workingOperations->generated)workingOperations->received=publishedOperations->received;memcpy(publishedOperations,workingOperations,sizeof(ops::Snapshot));xSemaphoreGive(dataMutex);operationsStatus("Agent operations connected",true);
  static uint32_t lastLog=0;static bool first=true;if(first||millis()-lastLog>60000){first=false;lastLog=millis();Serial.printf("Agent operations: systems %u, agents %u, tasks %u, events %u; demo=%d\n",unsigned(workingOperations->nSystems),unsigned(workingOperations->nAgents),unsigned(workingOperations->nTasks),unsigned(workingOperations->nEvents),int(workingOperations->demo));}return true;
}
// ---- machine control (machine_control.h; the collector's CONTROL.md) ----
// The device id and key live in NVS "homelab" (ctl_dev, ctl_key), read only here and wiped after use.
bool controlCredentials(char*device,size_t cap,uint8_t key[32]){
  Preferences p;if(!p.begin("homelab",true))return false;bool ok=false;
  if(p.isKey("ctl_dev")&&p.isKey("ctl_key")){String d=p.getString("ctl_dev",""),k=p.getString("ctl_key","");ok=control::validDevice(d.c_str())&&control::keyBytes(k.c_str(),key);if(ok)strlcpy(device,d.c_str(),cap);if(k.length())mbedtls_platform_zeroize(const_cast<char*>(k.c_str()),k.length());}
  p.end();return ok;
}
String controlUrl(const String&path){String endpoint=nodeEndpoint("");const char*suffix="/api/v1/snapshot";if(!endpoint.endsWith(suffix))return String();return endpoint.substring(0,endpoint.length()-strlen(suffix))+path;}
// One control request (GET when json is null); the answer lands in body. The HTTP status, 0 for none.
int controlHttp(const String&url,const char*json,size_t&used){
  used=0;WiFiClient plain;WiFiClientSecure secure;HTTPClient http;bool tls=url.startsWith("https://");if(tls){if(cfg.ca.isEmpty())return 0;secure.setCACert(cfg.ca.c_str());secure.setHandshakeTimeout(4);}
  // An action waits for Proxmox and its task (about 15 s at most on the collector).
  http.setConnectTimeout(1500);http.setTimeout(json?25000:4000);http.setReuse(false);http.setFollowRedirects(HTTPC_DISABLE_FOLLOW_REDIRECTS);
  if(!(tls?http.begin(secure,url):http.begin(plain,url)))return 0;configureHttp(http);http.addHeader("Authorization","Bearer "+cfg.token);http.addHeader("Accept","application/json");
  int code;if(json){http.addHeader("Content-Type","application/json");code=http.POST((uint8_t*)json,strlen(json));}else code=http.GET();
  recordHttpCode(code);if(code<=0){http.end();return 0;}
  if(http.getSize()>int(control::MAX_JSON)){http.end();return code;}
  BoundedBody sink(control::MAX_JSON);bool complete=readResponse(http,sink);http.end();if(complete&&!sink.overflow)used=sink.used;return code;
}
// The collector's own words ({"error": ...}) when it sent some.
void controlWhy(int code,size_t used,char*out,size_t cap){
  strlcpy(out,control::statusText(uint16_t(code>0?code:0)),cap);if(!used)return;
  PsramAllocator allocator;JsonDocument doc(&allocator);if(deserializeJson(doc,body,used,DeserializationOption::NestingLimit(4)))return;
  const char*e=doc["error"]|"";if(e[0])strlcpy(out,e,cap);
}
void controlListStatus(bool configured,uint16_t code,const char*message){
  xSemaphoreTake(dataMutex,portMAX_DELAY);controlState.configured=configured;controlState.loading=false;controlState.status=code;controlState.loadedAt=millis();
  if(!configured||code!=200)new(publishedControl)control::Model{};strlcpy(controlState.message,message,sizeof(controlState.message));controlState.revision++;xSemaphoreGive(dataMutex);
}
bool fetchControlTargets(){
  char device[33]{};uint8_t key[32];bool have=controlCredentials(device,sizeof(device),key);mbedtls_platform_zeroize(key,sizeof(key));
  if(!have){controlListStatus(false,0,"This board has no machine-control key.");return false;}
  String url=controlUrl(String("/api/v1/control/targets?device=")+device);if(url.isEmpty()){controlListStatus(false,0,"Machine control needs a central collector endpoint.");return false;}
  size_t used=0;int code=controlHttp(url,nullptr,used);
  if(code!=200||!used){char why[121];controlWhy(code,used,why,sizeof(why));controlListStatus(true,uint16_t(code>0?code:0),why);return false;}
  PsramAllocator allocator;JsonDocument doc(&allocator);
  if(deserializeJson(doc,body,used,DeserializationOption::NestingLimit(6))||doc.overflowed()||!control::parseTargets(doc,*workingControl,device)){controlListStatus(true,200,"Unsupported machine-control answer.");return false;}
  xSemaphoreTake(dataMutex,portMAX_DELAY);memcpy(publishedControl,workingControl,sizeof(control::Model));controlState.configured=true;controlState.loading=false;controlState.status=200;controlState.loadedAt=millis();
  strlcpy(controlState.device,device,sizeof(controlState.device));controlState.message[0]=0;controlState.revision++;xSemaphoreGive(dataMutex);return true;
}
void controlFinish(bool ok,uint16_t code,const char*message){
  char target[65];uint8_t action;
  xSemaphoreTake(dataMutex,portMAX_DELAY);controlState.busy=false;controlState.finished=true;controlState.ok=ok;controlState.status=code;strlcpy(controlState.result,message,sizeof(controlState.result));controlState.revision++;if(ok)forceFetch=true;strlcpy(target,controlState.target,sizeof(target));action=controlState.action;xSemaphoreGive(dataMutex);
  Serial.printf("Machine control: %s %s: %u %s\n",control::actionKey(action),target,unsigned(code),message);
}
bool hmacSha256(const uint8_t key[32],const char*message,uint8_t out[32]){
#if ESP_IDF_VERSION_MAJOR >= 6
  // mbedtls 4: PSA only. A volatile key, destroyed at once.
  if(psa_crypto_init()!=PSA_SUCCESS)return false;
  psa_key_attributes_t a=PSA_KEY_ATTRIBUTES_INIT;psa_set_key_type(&a,PSA_KEY_TYPE_HMAC);psa_set_key_bits(&a,256);
  psa_set_key_usage_flags(&a,PSA_KEY_USAGE_SIGN_MESSAGE);psa_set_key_algorithm(&a,PSA_ALG_HMAC(PSA_ALG_SHA_256));
  psa_key_id_t id=0;if(psa_import_key(&a,key,32,&id)!=PSA_SUCCESS)return false;
  size_t length=0;bool ok=psa_mac_compute(id,PSA_ALG_HMAC(PSA_ALG_SHA_256),reinterpret_cast<const uint8_t*>(message),strlen(message),out,32,&length)==PSA_SUCCESS&&length==32;
  psa_destroy_key(id);return ok;
#else
  const mbedtls_md_info_t*md=mbedtls_md_info_from_type(MBEDTLS_MD_SHA256);
  return md&&mbedtls_md_hmac(md,key,32,reinterpret_cast<const uint8_t*>(message),strlen(message),out)==0;
#endif
}
// Challenge, sign, confirm: the key signs here and never leaves the board.
void runControlAction(){
  xSemaphoreTake(dataMutex,portMAX_DELAY);char target[65];strlcpy(target,controlTargetId,sizeof(target));uint8_t action=controlActionBit;bool ack=controlAck;controlPending=false;xSemaphoreGive(dataMutex);
  char device[33]{};uint8_t key[32];
  if(!controlCredentials(device,sizeof(device),key)){mbedtls_platform_zeroize(key,sizeof(key));controlFinish(false,0,"This board has no machine-control key.");return;}
  String base=controlUrl("/api/v1/control/");if(base.isEmpty()){mbedtls_platform_zeroize(key,sizeof(key));controlFinish(false,0,"Machine control needs a central collector endpoint.");return;}
  char json[448];snprintf(json,sizeof(json),"{\"device\":\"%s\",\"target\":\"%s\",\"action\":\"%s\"}",device,target,control::actionKey(action));
  size_t used=0;int code=controlHttp(base+"challenge",json,used);char challenge[33]{};
  if(code==200&&used){PsramAllocator allocator;JsonDocument doc(&allocator);if(!deserializeJson(doc,body,used,DeserializationOption::NestingLimit(4))){const char*c=doc["challenge"]|"";if(strlen(c)==32)strlcpy(challenge,c,sizeof(challenge));}}
  if(!challenge[0]){mbedtls_platform_zeroize(key,sizeof(key));char why[121];controlWhy(code,used,why,sizeof(why));controlFinish(false,uint16_t(code>0?code:0),why);return;}
  char message[200];uint8_t mac[32];
  bool signedOk=control::signingMessage(message,sizeof(message),device,target,action,challenge,ack)&&hmacSha256(key,message,mac);
  mbedtls_platform_zeroize(key,sizeof(key));if(!signedOk){controlFinish(false,0,"Could not sign the request.");return;}
  char signature[65];control::hex(mac,sizeof(mac),signature);mbedtls_platform_zeroize(mac,sizeof(mac));
  snprintf(json,sizeof(json),"{\"device\":\"%s\",\"target\":\"%s\",\"action\":\"%s\",\"challenge\":\"%s\",\"protected_ack\":%s,\"signature\":\"%s\"}",device,target,control::actionKey(action),challenge,ack?"true":"false",signature);
  code=controlHttp(base+"execute",json,used);
  if(code==200&&used){PsramAllocator allocator;JsonDocument doc(&allocator);if(!deserializeJson(doc,body,used,DeserializationOption::NestingLimit(4))&&doc["ok"]==true){char done[121];strlcpy(done,doc["message"]|"Done.",sizeof(done));controlFinish(true,200,done);return;}}
  char why[121];controlWhy(code,used,why,sizeof(why));controlFinish(false,uint16_t(code>0?code:0),why);
}
void worker(void*){
  cfg.ssid=HOMELAB_DEFAULT_SSID;cfg.password=HOMELAB_DEFAULT_PASSWORD;cfg.endpoint=HOMELAB_DEFAULT_ENDPOINT;cfg.token=HOMELAB_DEFAULT_TOKEN;cfg.setupToken=HOMELAB_DEFAULT_SETUP_TOKEN;cfg.ca="";
  bool savedSettings=false;Preferences p;if(p.begin("homelab",true)){
    // Load saved settings as one set, so a later build cannot mix its password
    // or token with a different network saved through the setup portal.
    if(p.isKey("ssid")){savedSettings=true;cfg.ssid=p.getString("ssid","");cfg.password=p.getString("password","");cfg.endpoint=p.getString("endpoint",HOMELAB_DEFAULT_ENDPOINT);cfg.token=p.getString("token","");cfg.ca=p.getString("ca","");cfg.setupToken=p.getString("setup",cfg.endpoint==HOMELAB_DEFAULT_ENDPOINT?HOMELAB_DEFAULT_SETUP_TOKEN:"");}
    String saved=p.getString("node","");if(validNodeId(saved.c_str()))strlcpy(rememberedNode,saved.c_str(),sizeof(rememberedNode));p.end();
  }
  networkState.configured=glimdock::pairingSettingsValid(pairingSettings(cfg));
#if !defined(GLIMDOCK_PUBLIC_FIRMWARE) && __has_include("local_credentials.h")
  defaultPairingPending=glimdock::shouldPreserveDefaultPairing(true,savedSettings,true,pairingSettings(cfg));
#endif
  publishConnection();
  // ESP32-S3 requires modem sleep for Wi-Fi/BLE coexistence; disabling it
  // makes the controller abort when Bluetooth starts while Wi-Fi is active.
  WiFi.persistent(false);WiFi.mode(WIFI_STA);WiFi.setAutoReconnect(true);WiFi.setSleep(true);
  if(networkState.configured){WiFi.begin(cfg.ssid.c_str(),cfg.password.c_str());recovery.reset(millis(),false);status("Connecting to Wi-Fi");}else setupPortal();
  WiFi.onEvent([](WiFiEvent_t,WiFiEventInfo_t info){wifiReason.store(info.wifi_sta_disconnected.reason);wifiDisconnects.fetch_add(1);},ARDUINO_EVENT_WIFI_STA_DISCONNECTED);
  uint32_t nextFetch=0,nextOperations=0,nextChat=0;bool clockStarted=false,offlineReported=false;
  for(;;){
    uint32_t now=millis();
    applyConnection();manageNodes();
    persistSelection();xSemaphoreTake(dataMutex,portMAX_DELAY);bool fetchNow=forceFetch;forceFetch=false;xSemaphoreGive(dataMutex);if(fetchNow)nextFetch=now;xSemaphoreTake(dataMutex,portMAX_DELAY);bool operationsNow=forceOperations;forceOperations=false;xSemaphoreGive(dataMutex);if(operationsNow)nextOperations=now;xSemaphoreTake(dataMutex,portMAX_DELAY);bool chatNow=forceChat;forceChat=false;xSemaphoreGive(dataMutex);if(chatNow)nextChat=now;
    if(requestSetup){requestSetup=false;setupPortal();}
    if(portalActive){dns.processNextRequest();portal.handleClient();}
    if(restartAt&&int32_t(now-restartAt)>=0)ESP.restart();
    if(networkState.configured){
      if(WiFi.status()==WL_CONNECTED&&uint32_t(WiFi.localIP())!=0){
        offlineReported=false;
        if(!clockStarted){configTime(0,0,"pool.ntp.org","time.google.com");clockStarted=true;}
        if(int32_t(now-nextFetch)>=0){fetch();nextFetch=millis()+HOMELAB_POLL_MS;}
        if(int32_t(now-nextOperations)>=0){bool ok=fetchOperations();nextOperations=millis()+(ok?HOMELAB_POLL_MS:30000);}
        if(publishedChat&&int32_t(now-nextChat)>=0){bool ok=fetchChat();nextChat=millis()+(ok?HOMELAB_POLL_MS:10000);}
        if(publishedControl){xSemaphoreTake(dataMutex,portMAX_DELAY);bool act=controlPending,list=controlWanted&&!act;if(list)controlWanted=false;xSemaphoreGive(dataMutex);if(act)runControlAction();else if(list)fetchControlTargets();}
      }else if(publishedControl&&controlPending){xSemaphoreTake(dataMutex,portMAX_DELAY);controlPending=false;xSemaphoreGive(dataMutex);controlFinish(false,0,"Wi-Fi is not connected; nothing was sent.");
      }else if(!offlineReported){offlineReported=true;operationsStatus("Wi-Fi disconnected; agent data unavailable",false);status("Wi-Fi disconnected; reconnecting");Serial.printf("Wi-Fi link lost: reason=%lu; disconnects=%lu\n",(unsigned long)wifiReason.load(),(unsigned long)wifiDisconnects.load());}
      bool linked=WiFi.status()==WL_CONNECTED&&uint32_t(WiFi.localIP())!=0;
      if(recovery.reconnect(millis(),linked)){
        status(linked?"Recovering stalled collector connection":"Retrying Wi-Fi connection");
        Serial.printf("Network recovery: %s; transport failures=%lu\n",linked?"stalled transport":"offline station",(unsigned long)recovery.failures());
        // Preserve the station and BLE controller while auto-reassociation runs.
        WiFi.reconnect();nextFetch=nextOperations=millis();
      }
    }
    vTaskDelay(pdMS_TO_TICKS(20));
  }
}
}
bool requestNodeSelection(const char*id){if(!validNodeId(id)||!dataMutex||!publishedSnapshot||xSemaphoreTake(dataMutex,pdMS_TO_TICKS(2))!=pdTRUE)return false;int selected=nodeIndexForId(*publishedSnapshot,id);bool ok=selected>=0;if(ok&&strcmp(requestedNode,id)){NodeDescriptor node=publishedSnapshot->nodes[selected];chooseLocked(node);}xSemaphoreGive(dataMutex);return ok;}
bool readConnectionSettings(ConnectionSettings&out){if(!dataMutex||xSemaphoreTake(dataMutex,pdMS_TO_TICKS(2))!=pdTRUE)return false;out=connectionPublic;xSemaphoreGive(dataMutex);return true;}
bool requestConnectionUpdate(const ConnectionUpdate&update){if(!dataMutex||xSemaphoreTake(dataMutex,pdMS_TO_TICKS(2))!=pdTRUE)return false;bool ok=!connectionPublic.busy;if(ok){pendingConnection=update;connectionPending=true;connectionPublic.busy=true;connectionPublic.saved=false;strlcpy(connectionPublic.message,"Saving device settings...",sizeof(connectionPublic.message));connectionPublic.revision++;networkState.revision++;}xSemaphoreGive(dataMutex);return ok;}
bool readNodeConfiguration(NodeConfiguration&out){if(!dataMutex||xSemaphoreTake(dataMutex,pdMS_TO_TICKS(2))!=pdTRUE)return false;out=configurationPublic;xSemaphoreGive(dataMutex);return true;}
bool requestNodeConfiguration(){if(!dataMutex||xSemaphoreTake(dataMutex,pdMS_TO_TICKS(2))!=pdTRUE)return false;bool ok=!configurationPublic.busy;if(ok){configPending=1;configurationPublic.busy=true;configurationPublic.applying=false;configurationPublic.saved=false;strlcpy(configurationPublic.message,"Loading collector settings...",sizeof(configurationPublic.message));configurationPublic.revision++;networkState.revision++;}xSemaphoreGive(dataMutex);return ok;}
bool requestNodeUpsert(const NodeConfigDraft&draft,const char*version){if(!version||strlen(version)!=64||(draft.node.id[0]&&!validNodeId(draft.node.id))||!dataMutex||xSemaphoreTake(dataMutex,pdMS_TO_TICKS(2))!=pdTRUE)return false;bool ok=!configurationPublic.busy;if(ok){pendingNode=draft;strlcpy(pendingVersion,version,sizeof(pendingVersion));configPending=2;configurationPublic.busy=true;configurationPublic.applying=false;configurationPublic.saved=false;strlcpy(configurationPublic.message,"Saving node settings...",sizeof(configurationPublic.message));configurationPublic.revision++;networkState.revision++;}xSemaphoreGive(dataMutex);return ok;}
bool requestNodeDelete(const char*id,const char*version){if(!validNodeId(id)||!version||strlen(version)!=64||!dataMutex||xSemaphoreTake(dataMutex,pdMS_TO_TICKS(2))!=pdTRUE)return false;bool ok=!configurationPublic.busy;if(ok){strlcpy(pendingDeleteId,id,sizeof(pendingDeleteId));strlcpy(pendingVersion,version,sizeof(pendingVersion));configPending=3;configurationPublic.busy=true;configurationPublic.applying=false;configurationPublic.saved=false;strlcpy(configurationPublic.message,"Removing node...",sizeof(configurationPublic.message));configurationPublic.revision++;networkState.revision++;}xSemaphoreGive(dataMutex);return ok;}
bool readSnapshot(Snapshot &out,NetworkState &state){if(!dataMutex||xSemaphoreTake(dataMutex,pdMS_TO_TICKS(2))!=pdTRUE)return false;state=networkState;bool available=publishedSnapshot!=nullptr;if(available)memcpy(&out,publishedSnapshot,sizeof(Snapshot));xSemaphoreGive(dataMutex);return available;}
void startNetwork(){dataMutex=xSemaphoreCreateMutex();publishedSnapshot=(Snapshot*)heap_caps_malloc(sizeof(Snapshot),MALLOC_CAP_SPIRAM|MALLOC_CAP_8BIT);working=(Snapshot*)heap_caps_malloc(sizeof(Snapshot),MALLOC_CAP_SPIRAM|MALLOC_CAP_8BIT);publishedOperations=(ops::Snapshot*)heap_caps_malloc(sizeof(ops::Snapshot),MALLOC_CAP_SPIRAM|MALLOC_CAP_8BIT);publishedChat=(agentchat::Model*)heap_caps_malloc(sizeof(agentchat::Model),MALLOC_CAP_SPIRAM|MALLOC_CAP_8BIT);workingChat=(agentchat::Model*)heap_caps_malloc(sizeof(agentchat::Model),MALLOC_CAP_SPIRAM|MALLOC_CAP_8BIT);if(publishedChat&&workingChat){new(publishedChat)agentchat::Model{};new(workingChat)agentchat::Model{};}else{heap_caps_free(publishedChat);heap_caps_free(workingChat);publishedChat=workingChat=nullptr;Serial.println("Chat memory unavailable");}publishedControl=(control::Model*)heap_caps_malloc(sizeof(control::Model),MALLOC_CAP_SPIRAM|MALLOC_CAP_8BIT);workingControl=(control::Model*)heap_caps_malloc(sizeof(control::Model),MALLOC_CAP_SPIRAM|MALLOC_CAP_8BIT);if(publishedControl&&workingControl){new(publishedControl)control::Model{};new(workingControl)control::Model{};}else{heap_caps_free(publishedControl);heap_caps_free(workingControl);publishedControl=workingControl=nullptr;Serial.println("Machine control memory unavailable");}workingOperations=(ops::Snapshot*)heap_caps_malloc(sizeof(ops::Snapshot),MALLOC_CAP_SPIRAM|MALLOC_CAP_8BIT);body=(char*)heap_caps_malloc(MAX_JSON+1,MALLOC_CAP_SPIRAM|MALLOC_CAP_8BIT);if(!dataMutex||!publishedSnapshot||!working||!body||!publishedOperations||!workingOperations){heap_caps_free(publishedSnapshot);heap_caps_free(working);heap_caps_free(body);heap_caps_free(publishedOperations);heap_caps_free(workingOperations);publishedOperations=nullptr;workingOperations=nullptr;publishedSnapshot=nullptr;working=nullptr;body=nullptr;strlcpy(networkState.message,"PSRAM/network allocation failed",sizeof(networkState.message));Serial.println("PSRAM/network allocation failed");return;}new(publishedSnapshot)Snapshot{};new(working)Snapshot{};new(publishedOperations)ops::Snapshot{};new(workingOperations)ops::Snapshot{};if(xTaskCreatePinnedToCore(worker,"snapshot-http",HOMELAB_NETWORK_STACK,nullptr,1,nullptr,0)!=pdPASS){strlcpy(networkState.message,"Could not start network worker",sizeof(networkState.message));}}
void makeDemo(Snapshot &s){
  char selectedId[64];strlcpy(selectedId,s.node.id,sizeof(selectedId));
  new(&s)Snapshot{};s.valid=true;s.demo=true;s.received=millis();s.sequence=millis()/1000;s.generated=time(nullptr);strlcpy(s.host,"Virtual host",sizeof(s.host));strlcpy(s.ip,"demo-1.local",sizeof(s.ip));
  float wave=sin(millis()/12000.0f);s.cpu=18.4f+wave*7;s.memUsed=18.7*1073741824.0;s.memTotal=32.0*1073741824.0;s.temp=48+wave*2;s.watts=27.6+wave*4;s.mhz=1240;s.busyMhz=3260;s.uptime=8*86400;s.rx=2530000;s.tx=870000;s.read=12500000;s.write=3500000;s.iowait=1.2;s.arc=3.4*1073741824;s.swapUsed=0;s.swapTotal=4*1073741824.0;s.load[0]=1.14;s.load[1]=.92;s.load[2]=.81;
  s.nCores=12;for(int i=0;i<12;i++)s.cores[i]=8+(i*7)%35+wave*3;s.nCstates=3;strlcpy(s.cstateNames[0],"C1",12);s.cstates[0]=4.3;strlcpy(s.cstateNames[1],"C6",12);s.cstates[1]=34.4;strlcpy(s.cstateNames[2],"C10",12);s.cstates[2]=48.2;
  const char *names[]={"Home Assistant","Docker services","Windows lab"};s.nGuests=3;for(int i=0;i<3;i++){auto&g=s.guests[i];g.id=100+i;strlcpy(g.name,names[i],64);strlcpy(g.type,i==1?"lxc":"vm",8);strlcpy(g.status,"running",16);g.cpu=3.2+i*4;g.used=(1.2+i*2)*1073741824;g.total=(2+i*4)*1073741824.0;g.uptime=86400*3;g.rx=45000;g.tx=13000;g.read=123000;g.write=56000;}
  for(int i=0;i<s.nGuests;i++){auto&g=s.guests[i];strlcpy(g.memoryBasis,"guest-os",sizeof(g.memoryBasis));g.available=g.total-g.used;g.assigned=g.total;g.hostMem=g.used+256*1048576;g.pveUsed=g.hostMem;g.pveTotal=g.total;g.memUpdated=s.generated;g.memAge=0;}
  s.nGpus=2;for(int i=0;i<2;i++){auto&g=s.gpus[i];strlcpy(g.id,i?"demo:discrete":"demo:integrated",sizeof(g.id));strlcpy(g.name,i?"Discrete GPU (sample)":"Integrated GPU (sample)",sizeof(g.name));strlcpy(g.vendor,i?"NVIDIA":"Intel",sizeof(g.vendor));strlcpy(g.kind,i?"discrete":"integrated",sizeof(g.kind));strlcpy(g.owner,i?"vm:102":"host",sizeof(g.owner));strlcpy(g.status,i?"active":"inventory",sizeof(g.status));strlcpy(g.driver,i?"nvidia":"i915",sizeof(g.driver));g.updated=s.generated;g.age=0;if(i){g.utilization=24+wave*4;g.memUsed=2*1073741824.0;g.memTotal=8*1073741824.0;g.temp=48;g.power=35;g.graphicsMhz=1100;g.memoryMhz=5000;g.fan=0;}}
  s.nPools=2;for(int i=0;i<2;i++){auto&p=s.pools[i];strlcpy(p.name,i?"local-lvm":"local",64);strlcpy(p.status,"available",20);p.used=i?320e9:24e9;p.total=i?1e12:128e9;}
  s.nDisks=2;for(int i=0;i<2;i++){auto&d=s.disks[i];strlcpy(d.name,i?"sda":"nvme0n1",48);strlcpy(d.model,i?"Data SSD":"NVMe system SSD",64);strlcpy(d.health,"passed",20);strlcpy(d.status,"active",20);d.temp=i?35:42;d.read=4e6;d.write=1e6;}
  s.nSensors=5;const char *sn[]={"CPU package","Core 0","NVMe composite","CPU fan","Vcore"};const char *sk[]={"temperature","temperature","temperature","fan","voltage"};for(int i=0;i<5;i++){auto&v=s.sensors[i];strlcpy(v.name,sn[i],64);strlcpy(v.chip,i<2?"coretemp":"motherboard",48);strlcpy(v.kind,sk[i],16);strlcpy(v.unit,i==3?"RPM":i==4?"V":"C",12);v.value=i==3?940:i==4?1.12:48-i*3;v.high=i<3?80:NAN;v.crit=i<3?100:NAN;}
  const char*ids[]={"demo:virtual-host","demo:printer","demo:mac","demo:gateway"};const char*nodeNames[]={"Virtual host","Workshop printer","Sample Mac","Gateway"};s.nNodes=4;
  for(int i=0;i<4;i++){auto&n=s.nodes[i];strlcpy(n.id,ids[i],sizeof(n.id));strlcpy(n.name,nodeNames[i],sizeof(n.name));strlcpy(n.type,i==0?"proxmox":i==1?"klipper":"server",sizeof(n.type));strlcpy(n.platform,i==2?"macos":i==3?"router":"linux",sizeof(n.platform));strlcpy(n.status,"healthy",sizeof(n.status));snprintf(n.address,sizeof(n.address),"demo-%d.local",i+1);auto&v=n.summary;v.available=true;strlcpy(v.status,"healthy",sizeof(v.status));v.generated=s.generated;v.age=0;v.cpu=i==3?8.0f:i==2?12.0f:s.cpu;v.memory=i==3?35.0f:i==2?42.0f:s.memUsed/s.memTotal*100;v.temp=i==1?220.0f:i==3?36.0f:s.temp;v.sensors=i==1?4:s.nSensors;v.guests=i==0?s.nGuests:0;if(i==1){v.progress=65.5f;strlcpy(v.printState,"printing",sizeof(v.printState));}}
  int selected=nodeIndexForId(s,selectedId);if(selected<0)selected=0;s.node=s.nodes[selected];strlcpy(s.host,s.node.name,sizeof(s.host));strlcpy(s.ip,s.node.address,sizeof(s.ip));
  if(selected==1){s.nGuests=s.nPools=s.nDisks=s.nSensors=s.nGpus=s.nCores=s.nCstates=0;s.cpu=UNKNOWN;s.memUsed=s.memTotal=NAN;auto&p=s.printer;p.present=true;strlcpy(p.id,s.node.id,sizeof(p.id));strlcpy(p.name,s.node.name,sizeof(p.name));strlcpy(p.klippyState,"ready",sizeof(p.klippyState));strlcpy(p.state,"printing",sizeof(p.state));strlcpy(p.filename,"demo_bracket.gcode",sizeof(p.filename));p.progress=65.5;p.printDuration=3600;p.remaining=1800;p.eta=s.generated+1800;p.updated=s.generated;p.age=0;p.nHeaters=2;strlcpy(p.heaters[0].name,"extruder",sizeof(p.heaters[0].name));p.heaters[0].temp=220;p.heaters[0].target=220;p.heaters[0].duty=37.5;strlcpy(p.heaters[1].name,"heater_bed",sizeof(p.heaters[1].name));p.heaters[1].temp=60;p.heaters[1].target=60;p.heaters[1].duty=22;}
  else if(selected>=2){s.cpu=s.node.summary.cpu;s.memUsed=s.memTotal*s.node.summary.memory/100;s.temp=s.node.summary.temp;s.nGuests=s.nGpus=s.nCstates=0;s.arc=NAN;strlcpy(s.pools[0].name,"System",sizeof(s.pools[0].name));strlcpy(s.pools[1].name,"Data",sizeof(s.pools[1].name));if(selected==2){strlcpy(s.osRelease,"macOS (sample)",sizeof(s.osRelease));strlcpy(s.architecture,"arm64",sizeof(s.architecture));s.batteryPercent=78;s.batteryPlugged=1;}else{strlcpy(s.osRelease,"Router OS (sample)",sizeof(s.osRelease));s.nPools=s.nDisks=0;}}
}

bool readOperations(ops::Snapshot&out,ops::Network&state){if(!dataMutex||!publishedOperations||xSemaphoreTake(dataMutex,pdMS_TO_TICKS(2))!=pdTRUE)return false;state=operationsNetwork;memcpy(&out,publishedOperations,sizeof(out));xSemaphoreGive(dataMutex);return true;}
void requestOperationsRefresh(){if(!dataMutex||xSemaphoreTake(dataMutex,pdMS_TO_TICKS(2))!=pdTRUE)return;forceOperations=true;xSemaphoreGive(dataMutex);}
// Chat requests replace the current one; an older response can never land in a newer view.
bool requestAgentChat(const char*system,bool card,const char*id){
  if(!agentchat::validId(system)||!agentchat::validId(id)||!dataMutex||!publishedChat||xSemaphoreTake(dataMutex,pdMS_TO_TICKS(5))!=pdTRUE)return false;
  bool same=publishedChat->valid&&publishedChat->card==card&&!strcmp(publishedChat->system,system)&&!strcmp(publishedChat->id,id);
  if(!same)new(publishedChat)agentchat::Model{};strlcpy(chatSystem,system,sizeof(chatSystem));strlcpy(chatId,id,sizeof(chatId));chatCard=card;
  chatState.active=true;chatState.loading=!same;chatState.generation++;chatState.revision++;strlcpy(chatState.message,"Loading conversation...",sizeof(chatState.message));forceChat=true;xSemaphoreGive(dataMutex);return true;
}
void stopAgentChat(){if(!dataMutex||xSemaphoreTake(dataMutex,pdMS_TO_TICKS(5))!=pdTRUE)return;chatState.active=false;chatState.loading=false;chatState.generation++;chatState.revision++;if(publishedChat)new(publishedChat)agentchat::Model{};xSemaphoreGive(dataMutex);}
bool readAgentChat(agentchat::Model&out,agentchat::State&state){if(!dataMutex||!publishedChat||xSemaphoreTake(dataMutex,pdMS_TO_TICKS(2))!=pdTRUE)return false;state=chatState;memcpy(&out,publishedChat,sizeof(out));xSemaphoreGive(dataMutex);return true;}
// Machine control: the list for this device (fetched by the network task), and one action at a time.
bool requestControlTargets(){if(!dataMutex||!publishedControl||xSemaphoreTake(dataMutex,pdMS_TO_TICKS(5))!=pdTRUE)return false;controlWanted=true;controlState.loading=true;controlState.revision++;xSemaphoreGive(dataMutex);return true;}
bool readControl(control::Model&out,control::State&state){if(!dataMutex||!publishedControl||xSemaphoreTake(dataMutex,pdMS_TO_TICKS(2))!=pdTRUE)return false;state=controlState;memcpy(&out,publishedControl,sizeof(out));xSemaphoreGive(dataMutex);return true;}
bool requestControlAction(const char*target,uint8_t action,bool protectedAck){
  if(!control::validId(target)||!control::actionBit(control::actionKey(action))||!dataMutex||!publishedControl||xSemaphoreTake(dataMutex,pdMS_TO_TICKS(5))!=pdTRUE)return false;
  bool ok=controlState.configured&&!controlState.busy&&!controlPending;
  if(ok){strlcpy(controlTargetId,target,sizeof(controlTargetId));controlActionBit=action;controlAck=protectedAck;controlPending=true;controlState.busy=true;controlState.finished=false;controlState.ok=false;controlState.status=0;strlcpy(controlState.target,target,sizeof(controlState.target));controlState.action=action;strlcpy(controlState.result,"Asking the collector...",sizeof(controlState.result));controlState.revision++;}
  xSemaphoreGive(dataMutex);return ok;
}
