# Games: ten retro 3D games drawn in software on one small engine (games_3d.h and the
# modules on it: light, effects, sky, terrain, models, vehicles).
idf_component_register(
    SRCS "src/games_ui.cpp" "src/games_picker.cpp" "src/games_common.cpp" "src/games_3d.cpp" "src/game_crypt.cpp" "src/game_starbore.cpp" "src/game_skyglide.cpp"
         "src/game_jellystorm.cpp" "src/game_pinball.cpp" "src/game_rally.cpp" "src/game_tiltway.cpp" "src/game_siege.cpp"
         "src/game_echo.cpp" "src/games_light.cpp" "src/games_fx.cpp" "src/games_sky.cpp" "src/games_terrain.cpp" "src/games_model.cpp"
         "src/games_vehicle.cpp" "src/games_vehicle_fx.cpp" "src/ridgeback_world.cpp" "src/ridgeback_truck.cpp" "src/ridgeback_draw.cpp"
         "src/game_ridgeback.cpp"
    INCLUDE_DIRS "include"
    PRIV_INCLUDE_DIRS "src"
    REQUIRES lvgl
    PRIV_REQUIRES mosaico_ui nvs_flash log esp_timer)
# The games' drawing is the hot loop: full optimisation, relaxed float rules.
set_source_files_properties(src/games_common.cpp src/games_3d.cpp src/game_crypt.cpp src/game_starbore.cpp src/game_skyglide.cpp
    src/game_jellystorm.cpp src/game_pinball.cpp src/game_rally.cpp src/game_tiltway.cpp src/game_siege.cpp src/game_echo.cpp
    src/games_light.cpp src/games_fx.cpp src/games_sky.cpp src/games_terrain.cpp src/games_model.cpp src/games_vehicle.cpp
    src/games_vehicle_fx.cpp src/ridgeback_world.cpp src/ridgeback_truck.cpp src/ridgeback_draw.cpp src/game_ridgeback.cpp
    PROPERTIES COMPILE_OPTIONS "-O3;-ffast-math")
