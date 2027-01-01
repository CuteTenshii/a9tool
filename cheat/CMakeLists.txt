add_library(cheat SHARED
    dllmain.cpp
    hooks/d3d12_hook.cpp
    game/race.cpp
    game/car.cpp
    game/garage.cpp
    game/collectible.cpp
    game/career.cpp
    game/requests.cpp
    game/camera_pose.cpp
    game/ai_steering.cpp
    game/road.cpp
    game/hud.cpp
    game/menus.cpp
    game/player.cpp
    game/screens.cpp
    game/wallet.cpp
    game/text.cpp
    game/ui.cpp
    game/racer_state.cpp
    game/build_guard.cpp
    features/esp.cpp
    features/scanner.cpp
    features/speedhack.cpp
    features/fov.cpp
    features/nitro.cpp
    features/invuln.cpp
    features/respawn.cpp
    features/replay.cpp
    features/replay_hud.cpp
    features/autopilot.cpp
    features/drive_log.cpp
    features/speedrun.cpp
    features/corners.cpp
    features/route.cpp
    features/road_history.cpp
    features/rivals.cpp
    features/pickups.cpp
    features/evidence.cpp
    features/countdown.cpp
    features/wallet.cpp
    features/car_spoof.cpp
    features/rank_spoof.cpp
    features/encounters.cpp
    features/player_profile.cpp
    features/garage.cpp
    features/goals.cpp
    features/underpowered.cpp
    features/hints.cpp
    features/analytics.cpp
    features/reconnect.cpp
    features/car_names.cpp
    features/result_ping.cpp
    features/platform_icon.cpp
    features/device_id.cpp
    features/claim_request.cpp
    features/claims.cpp
    features/packs.cpp
    features/season.cpp
    features/season_rewards.cpp
    features/map_rewards.cpp
    features/collector.cpp
    features/car_unlock.cpp
    features/car_assembly.cpp
    features/star_up.cpp
    features/auto_upgrade.cpp
    features/car_news.cpp
    features/reward_names.cpp
    features/reward_screens.cpp
    features/screen_log.cpp
    features/multiplier.cpp
    features/ads_block.cpp
    features/farm.cpp
    features/farm_hud.cpp
    features/restart.cpp
    features/best_time.cpp
    game/daily_event.cpp
    game/solo_rewards.cpp
    game/special_event.cpp
    game/refill_popup.cpp
    game/multiplayer.cpp
    features/lifecycle.cpp
    features/menu.cpp
    features/menu/general_tab.cpp
    features/menu/visuals_tab.cpp
    features/menu/race_tab.cpp
    features/menu/farm_section.cpp
    features/menu/players_tab.cpp
    features/menu/rewards_tab.cpp
    features/menu/auto_upgrade_section.cpp
    features/menu/scan_tab.cpp
    features/menu/debug_tab.cpp
    features/menu/replay_controls.cpp
    features/notify.cpp
    features/config.cpp
    utils/log.cpp
    utils/unwind.cpp
    utils/memory.cpp
    utils/math.cpp
    utils/binfile.cpp
    utils/data_file.cpp
    utils/crash.cpp
)

target_include_directories(cheat PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})

# Warnings on our own code only — vendor/ builds as separate targets and is not
# affected. -Wno-invalid-offsetof/-Wno-cast-function-type would just be noise
# here: reinterpreting game pointers is the whole point of this DLL.
if(CMAKE_CXX_COMPILER_ID STREQUAL "GNU")
    target_compile_options(cheat PRIVATE -Wall -Wextra -Wno-unused-parameter)
endif()

if(WIN32)
    target_compile_definitions(cheat PRIVATE NOMINMAX WIN32_LEAN_AND_MEAN)
endif()

target_link_libraries(cheat PRIVATE
    imgui
    minhook
    d3d12
    dxgi
    dxguid
    d3dcompiler
    psapi
    dwmapi
    dbghelp
)

# Statically embed all MinGW runtimes (libgcc, libstdc++, libwinpthread) so the
# injected DLL has no external MinGW dependencies. -static lets the linker use
# .a over .dll.a where available; Windows system DLLs (d3d12, dxgi, kernel32...)
# have no static counterpart in MinGW so they remain dynamic as intended.
# MSVC builds get the equivalent from CMAKE_MSVC_RUNTIME_LIBRARY at the root.
if(MINGW)
    target_link_options(cheat PRIVATE -static)
endif()

set_target_properties(cheat PROPERTIES
    OUTPUT_NAME "a9cheat"
    PREFIX ""
    SUFFIX ".dll"
)
