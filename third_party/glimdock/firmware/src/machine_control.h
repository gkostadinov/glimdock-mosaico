#pragma once
// Machine control through the collector (glimdock-control/1; the collector's
// collector-rs/docs/CONTROL.md): the machines this device may restart, shut
// down or start, and one action at a time. Each action is confirmed with a
// one-time challenge that the device signs with its own key (HMAC-SHA256);
// the key never leaves the device. The collector decides what is allowed;
// the device's UI decides who may ask (the Mosaico port: full mode only).
#include <ArduinoJson.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
namespace control {
constexpr uint8_t MAX_TARGETS=32;
constexpr size_t MAX_JSON=12*1024;
constexpr uint32_t REFRESH_MS=60000;  // the list, while a page that uses it is open
enum Action:uint8_t{RESTART=1,SHUTDOWN=2,START=4};
struct Target{char id[65]{},name[65]{},system[64]{},kind[5]{},node[64]{};uint32_t vmid=0;uint8_t actions=0;bool guarded=false;};
struct Model{bool valid=false;uint8_t count=0;Target targets[MAX_TARGETS];};
struct State{
  bool configured=false;  // a device id and key are saved on this board
  bool loading=false;     // the list is being fetched
  bool busy=false;        // an action is between its request and its answer
  bool finished=false,ok=false;  // the last action's answer
  uint16_t status=0;      // its HTTP status (0: no answer)
  uint32_t revision=0,loadedAt=0;
  char device[33]{};
  char target[65]{};uint8_t action=0;  // the last action asked
  char result[121]{};     // that action's answer (or progress), in words
  char message[121]{};    // why there is no list (a missing key, the collector's error)
};
inline const char*actionKey(uint8_t a){return a==RESTART?"restart":a==SHUTDOWN?"shutdown":a==START?"start":"";}
inline uint8_t actionBit(const char*k){return !k?0:!strcmp(k,"restart")?RESTART:!strcmp(k,"shutdown")?SHUTDOWN:!strcmp(k,"start")?START:0;}
inline const char*actionVerb(uint8_t a){return a==RESTART?"Restart":a==SHUTDOWN?"Shut down":a==START?"Start":"";}
// Ids as the collector validates them: letters, digits and . _ : - (not first).
inline bool validId(const char*id,size_t max=64){
  if(!id||!id[0]||strlen(id)>max)return false;
  for(size_t i=0;id[i];i++){char c=id[i];if(!((c>='a'&&c<='z')||(c>='A'&&c<='Z')||(c>='0'&&c<='9')||(i&&(c==':'||c=='.'||c=='_'||c=='-'))))return false;}
  return true;
}
// A device id: lowercase letters, digits and . _ - (not first), up to 32.
inline bool validDevice(const char*id){
  if(!id||!id[0]||strlen(id)>32)return false;
  for(size_t i=0;id[i];i++){char c=id[i];if(!((c>='a'&&c<='z')||(c>='0'&&c<='9')||(i&&(c=='.'||c=='_'||c=='-'))))return false;}
  return true;
}
// A device key as saved: exactly 64 hex digits.
inline bool validKeyHex(const char*hex){
  if(!hex||strlen(hex)!=64)return false;
  for(size_t i=0;i<64;i++){char c=hex[i];if(!((c>='0'&&c<='9')||(c>='a'&&c<='f')||(c>='A'&&c<='F')))return false;}
  return true;
}
inline bool keyBytes(const char*hex,uint8_t out[32]){
  if(!validKeyHex(hex))return false;
  auto v=[](char c)->uint8_t{return c<='9'?c-'0':(c|0x20)-'a'+10;};
  for(int i=0;i<32;i++)out[i]=uint8_t(v(hex[2*i])<<4|v(hex[2*i+1]));
  return true;
}
// What the device signs: six lines, no final newline (CONTROL.md).
inline bool signingMessage(char*out,size_t cap,const char*device,const char*target,uint8_t action,const char*challenge,bool ack){
  if(!out||!validDevice(device)||!validId(target)||!actionBit(actionKey(action))||!challenge||strlen(challenge)!=32)return false;
  int n=snprintf(out,cap,"glimdock-control/1\n%s\n%s\n%s\n%s\n%d",device,target,actionKey(action),challenge,ack?1:0);
  return n>0&&size_t(n)<cap;
}
inline void hex(const uint8_t*in,size_t n,char*out){static const char d[]="0123456789abcdef";for(size_t i=0;i<n;i++){out[2*i]=d[in[i]>>4];out[2*i+1]=d[in[i]&15];}out[2*n]=0;}
template<size_t N>inline bool copy(char(&out)[N],JsonVariantConst v){
  if(!v.is<const char*>())return false;const char*s=v.as<const char*>();if(strlen(s)>=N)return false;strcpy(out,s);return true;
}
// The targets answer, for this device only; any other shape leaves it invalid.
inline bool parseTargets(JsonDocument&doc,Model&out,const char*device){
  new(&out)Model{};
  if(strcmp(doc["schema"]|"","glimdock-control/1")||strcmp(doc["device"]|"",device)||!doc["targets"].is<JsonArrayConst>())return false;
  for(JsonObjectConst t:doc["targets"].as<JsonArrayConst>()){
    if(out.count>=MAX_TARGETS)break;
    Target&r=out.targets[out.count];
    if(!copy(r.id,t["id"])||!validId(r.id)||!copy(r.name,t["name"])||!copy(r.system,t["system"])||!copy(r.kind,t["kind"])||!copy(r.node,t["node"]))return false;
    if(strcmp(r.kind,"vm")&&strcmp(r.kind,"lxc")&&strcmp(r.kind,"node"))return false;
    r.vmid=t["vmid"].is<uint32_t>()?t["vmid"].as<uint32_t>():0;
    if(strcmp(r.kind,"node")&&!r.vmid)return false;
    if(!t["actions"].is<JsonArrayConst>())return false;
    for(JsonVariantConst a:t["actions"].as<JsonArrayConst>())r.actions|=actionBit(a|"");
    r.guarded=t["protected"]==true;
    if(r.actions)out.count++;
  }
  out.valid=true;return true;
}
// A guest's target (type "vm" or "lxc", as the snapshot names it), or a node's.
inline const Target*findGuest(const Model&m,const char*system,const char*type,uint32_t vmid){
  if(!m.valid||!system||!type)return nullptr;
  for(uint8_t i=0;i<m.count;i++){const Target&t=m.targets[i];if(t.vmid==vmid&&!strcmp(t.kind,type)&&!strcmp(t.system,system))return &t;}
  return nullptr;
}
inline const Target*findNode(const Model&m,const char*system){
  if(!m.valid||!system)return nullptr;
  for(uint8_t i=0;i<m.count;i++){const Target&t=m.targets[i];if(!strcmp(t.kind,"node")&&!strcmp(t.system,system))return &t;}
  return nullptr;
}
inline const Target*findId(const Model&m,const char*id){
  if(!m.valid||!id)return nullptr;
  for(uint8_t i=0;i<m.count;i++)if(!strcmp(m.targets[i].id,id))return &m.targets[i];
  return nullptr;
}
// Words for an HTTP answer without a usable body.
inline const char*statusText(uint16_t code){
  switch(code){
    case 0:return "The collector did not answer.";
    case 401:return "The collector rejected the display key.";
    case 403:return "The collector refused this board.";
    case 404:return "Machine control is not set up on the collector.";
    case 409:return "The machine is not in a state for that; try again.";
    case 429:return "Too many machine actions; wait a little.";
    case 502:return "Proxmox could not do it.";
    case 503:return "Machine control is unavailable on the collector.";
    default:return "Machine control failed.";
  }
}
}
// The network task's side (network.cpp). Any task may call these.
bool requestControlTargets();
bool readControl(control::Model&out,control::State&state);
// One action at a time; false while another is busy or nothing is set up.
bool requestControlAction(const char*target,uint8_t action,bool protectedAck);
#ifdef HOMELAB_NATIVE_PREVIEW
// Host preview: made-up targets for the demo host and an answer at once.
inline control::Model&controlPreviewModel(){static control::Model m;return m;}
inline control::State&controlPreviewState(){static control::State s;return s;}
inline bool requestControlTargets(){
  auto&m=controlPreviewModel();auto&s=controlPreviewState();if(m.valid)return true;
  m.valid=true;m.count=0;s.configured=true;strcpy(s.device,"preview");s.revision++;
  const char*names[]={"Home Assistant","Docker services","Windows lab"};
  for(int i=0;i<3;i++){auto&t=m.targets[m.count++];snprintf(t.id,sizeof(t.id),"demo-%d",100+i);strcpy(t.name,names[i]);strcpy(t.system,"demo:virtual-host");strcpy(t.kind,i==1?"lxc":"vm");strcpy(t.node,"pve-demo");t.vmid=100+i;t.actions=control::RESTART|control::SHUTDOWN|control::START;}
  auto&n=m.targets[m.count++];strcpy(n.id,"demo-node");strcpy(n.name,"Virtual host");strcpy(n.system,"demo:virtual-host");strcpy(n.kind,"node");strcpy(n.node,"pve-demo");n.actions=control::RESTART;n.guarded=true;
  return true;
}
inline bool readControl(control::Model&out,control::State&state){out=controlPreviewModel();state=controlPreviewState();return true;}
inline bool requestControlAction(const char*target,uint8_t action,bool){
  auto&s=controlPreviewState();const control::Target*t=control::findId(controlPreviewModel(),target);if(!t)return false;
  strcpy(s.target,target);s.action=action;s.busy=false;s.finished=true;s.ok=true;s.status=200;s.revision++;
  snprintf(s.result,sizeof(s.result),"%s is %s",t->name,action==control::START?"starting":action==control::SHUTDOWN?"shutting down":"restarting");
  return true;
}
#endif
