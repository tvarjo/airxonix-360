cmake_minimum_required(VERSION 3.25)
project(airxonix_360 LANGUAGES C ASM)

set(TITLE_DIB "${CMAKE_CURRENT_SOURCE_DIR}/build/assets/pe/program.exe/2/TITLE/1049.bin")
set(BITMAP_PACK "${CMAKE_CURRENT_SOURCE_DIR}/build/assets/pe/program.exe/BIN/BMPPACK/1049.bin")
set(UI_PACK "${CMAKE_CURRENT_SOURCE_DIR}/build/assets/ui.argb")
set(LEVEL_PACK "${CMAKE_CURRENT_SOURCE_DIR}/build/assets/pe/program.exe/BIN/SOUNDINF/1049.bin")
set(WAVE_INDEX "${CMAKE_CURRENT_SOURCE_DIR}/build/assets/pe/program.exe/BIN/WAVEPACK/1049.bin")
set(MESH_PACK "${CMAKE_CURRENT_SOURCE_DIR}/original-meshes.axm")
configure_file(title.S.in title.S @ONLY)
set_source_files_properties("${CMAKE_CURRENT_BINARY_DIR}/title.S" PROPERTIES
    OBJECT_DEPENDS "${TITLE_DIB};${BITMAP_PACK};${UI_PACK};${LEVEL_PACK};${WAVE_INDEX};${MESH_PACK}")

add_executable(airxonix-title title.c "${CMAKE_CURRENT_BINARY_DIR}/title.S")
target_compile_features(airxonix-title PRIVATE c_std_17)
target_compile_options(airxonix-title PRIVATE -Wall -Wextra -Werror)
target_compile_definitions(airxonix-title PRIVATE AX_TITLE_DIAGNOSTIC)
xsdk_add_xex(airxonix-title TITLE_ID 0x41584F4E NAME "AirXonix Title Test" VERSION 0.1.0.0)

add_executable(airxonix title.c frontend.c levels.c game.c audio.c saves.c storage.c raster3d.c scene3d.c cinematic.c gpu3d.c
    "${CMAKE_CURRENT_BINARY_DIR}/title.S")
target_compile_features(airxonix PRIVATE c_std_17)
target_compile_options(airxonix PRIVATE -Wall -Wextra -Werror)
target_link_libraries(airxonix PRIVATE m)
xsdk_add_shaders(airxonix frame.vert frame.frag shadow.frag)
xsdk_add_xex(airxonix TITLE_ID 0x41584F4E NAME "AirXonix" VERSION 0.5.3.0)
