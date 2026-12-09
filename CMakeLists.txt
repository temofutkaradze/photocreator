cmake_minimum_required(VERSION 3.21)
project(photocreator VERSION 0.1.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
if(MSVC)
  set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
  add_compile_options(/W4 /utf-8)
  add_compile_definitions(UNICODE _UNICODE NOMINMAX)
endif()

set(ORT_DIR "" CACHE PATH "Extracted ONNX Runtime release folder")
set(WEBVIEW2_DIR "" CACHE PATH "Extracted Microsoft.Web.WebView2 NuGet package")

add_library(pc_core STATIC src/sha256.cpp src/image_ops.cpp src/models.cpp)
target_include_directories(pc_core PUBLIC src)

enable_testing()
add_executable(native_tests tests/native_tests.cpp)
target_link_libraries(native_tests PRIVATE pc_core)
add_test(NAME native COMMAND native_tests)

if(ORT_DIR)
  find_library(ORT_LIBRARY onnxruntime PATHS "${ORT_DIR}/lib" NO_DEFAULT_PATH REQUIRED)
  add_library(pc_engine STATIC src/engine.cpp)
  target_include_directories(pc_engine PUBLIC "${ORT_DIR}/include")
  target_link_libraries(pc_engine PUBLIC pc_core "${ORT_LIBRARY}")

  add_executable(photocreator-cli src/cli.cpp)
  target_link_libraries(photocreator-cli PRIVATE pc_engine)
  if(WIN32)
    add_library(pc_net STATIC src/fetch_win.cpp)
    target_include_directories(pc_net PUBLIC src)
    target_link_libraries(pc_net PUBLIC winhttp)
    target_link_libraries(photocreator-cli PRIVATE pc_net)
    add_custom_command(TARGET photocreator-cli POST_BUILD
      COMMAND ${CMAKE_COMMAND} -E copy_if_different "${ORT_DIR}/lib/onnxruntime.dll" $<TARGET_FILE_DIR:photocreator-cli>)
  endif()
endif()

# The graphics card option needs the DirectML build of ONNX Runtime (see the build workflow).
if(ORT_DIR AND EXISTS "${ORT_DIR}/include/dml_provider_factory.h" AND EXISTS "${ORT_DIR}/lib/DirectML.dll")
  set(HAVE_DIRECTML ON)
endif()

if(WIN32 AND ORT_DIR AND WEBVIEW2_DIR)
  add_executable(PhotoCreator WIN32 src/app.cpp)
  target_include_directories(PhotoCreator PRIVATE "${WEBVIEW2_DIR}/build/native/include")
  target_link_libraries(PhotoCreator PRIVATE pc_engine pc_net
    "${WEBVIEW2_DIR}/build/native/x64/WebView2LoaderStatic.lib" shlwapi shell32 ole32 user32 gdi32 advapi32 version uuid)
  add_custom_command(TARGET PhotoCreator POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E copy_if_different "${ORT_DIR}/lib/onnxruntime.dll" $<TARGET_FILE_DIR:PhotoCreator>
    COMMAND ${CMAKE_COMMAND} -E copy_directory "${CMAKE_SOURCE_DIR}/ui" $<TARGET_FILE_DIR:PhotoCreator>/ui)

  install(TARGETS PhotoCreator RUNTIME DESTINATION .)
  install(FILES "${ORT_DIR}/lib/onnxruntime.dll" LICENSE README.md DESTINATION .)
  if(HAVE_DIRECTML)
    install(FILES "${ORT_DIR}/lib/DirectML.dll" DESTINATION .)
  endif()
  install(FILES "${ORT_DIR}/LICENSE" DESTINATION . RENAME ONNXRUNTIME-LICENSE.txt)
  install(FILES "${ORT_DIR}/ThirdPartyNotices.txt" DESTINATION . RENAME ONNXRUNTIME-ThirdPartyNotices.txt)
  install(DIRECTORY ui DESTINATION .)
  # onnxruntime.dll needs the Visual C++ runtime; ship it so nothing else must be installed.
  set(CMAKE_INSTALL_SYSTEM_RUNTIME_DESTINATION .)
  include(InstallRequiredSystemLibraries)
endif()

if(HAVE_DIRECTML AND WIN32)
  foreach(target photocreator-cli PhotoCreator)
    if(TARGET ${target})
      add_custom_command(TARGET ${target} POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E copy_if_different "${ORT_DIR}/lib/DirectML.dll" $<TARGET_FILE_DIR:${target}>)
    endif()
  endforeach()
endif()
