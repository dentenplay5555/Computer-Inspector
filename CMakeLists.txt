cmake_minimum_required(VERSION 3.16)
project(ComputerInspector C CXX)   # C: mbedTLS is written in C
if(WIN32)
  enable_language(RC)              # the agent's icon
endif()
# before the libraries below, or they are built without optimisation (slow tls)
if(NOT CMAKE_BUILD_TYPE)
  set(CMAKE_BUILD_TYPE Release)
endif()
include(FetchContent)
set(BUILD_SHARED_LIBS OFF CACHE BOOL "" FORCE)

# TLS (wss:// for agents, https:// for the dashboard) through mbedTLS 3.6 LTS (Apache-2.0),
# downloaded and built with the project, so no system OpenSSL is needed on any OS.
set(ENABLE_TESTING  OFF CACHE BOOL "" FORCE)
set(ENABLE_PROGRAMS OFF CACHE BOOL "" FORCE)
set(GEN_FILES       OFF CACHE BOOL "" FORCE)   # the release archive already has them
set(MBEDTLS_FATAL_WARNINGS     OFF CACHE BOOL "" FORCE)
set(USE_STATIC_MBEDTLS_LIBRARY ON  CACHE BOOL "" FORCE)
set(USE_SHARED_MBEDTLS_LIBRARY OFF CACHE BOOL "" FORCE)
FetchContent_Declare(mbedtls
  URL      https://github.com/Mbed-TLS/mbedtls/releases/download/mbedtls-3.6.2/mbedtls-3.6.2.tar.bz2
  URL_HASH SHA256=8b54fb9bcf4d5a7078028e0520acddefb7900b3e66fec7f7175bb5b7d85ccdca
  DOWNLOAD_EXTRACT_TIMESTAMP TRUE
)
# thread-safe mbedtls (every connection has its own thread): common/mbedtls_user_config.h
set(MBEDTLS_USER_CONFIG_FILE "${CMAKE_SOURCE_DIR}/common/mbedtls_user_config.h" CACHE FILEPATH "" FORCE)
if (NOT MSVC)
  set(LINK_WITH_PTHREAD ON CACHE BOOL "" FORCE)
endif()
FetchContent_MakeAvailable(mbedtls)
# zero the complete mac operation: its union initializer does not initialize the
# inactive hmac context, which can leave a garbage psa hash operation id
set(_mbedtls_mac_source "${mbedtls_SOURCE_DIR}/library/psa_crypto_mac.c")
file(READ "${_mbedtls_mac_source}" _mbedtls_mac_contents)
if (_mbedtls_mac_contents MATCHES "mbedtls_psa_mac_operation_t operation = MBEDTLS_PSA_MAC_OPERATION_INIT;")
  string(REPLACE
    "mbedtls_psa_mac_operation_t operation = MBEDTLS_PSA_MAC_OPERATION_INIT;"
    "mbedtls_psa_mac_operation_t operation;\n    memset(&operation, 0, sizeof(operation));"
    _mbedtls_mac_contents "${_mbedtls_mac_contents}")
  file(WRITE "${_mbedtls_mac_source}" "${_mbedtls_mac_contents}")
elseif (NOT _mbedtls_mac_contents MATCHES "memset\\(&operation, 0, sizeof\\(operation\\)\\)")
  message(FATAL_ERROR "could not apply the mbedtls psa mac context initialization fix")
endif()
set(MBEDTLS_LIBS mbedtls mbedx509 mbedcrypto)
if (MSVC)
  # mbedtls/threading.h includes "threading_alt.h" (windows critical sections)
  foreach (t ${MBEDTLS_LIBS})
    target_include_directories(${t} PUBLIC ${CMAKE_SOURCE_DIR}/common)
  endforeach()
endif()

# IXWebSocket with TLS through that mbedTLS (also on macOS, where it would pick SecureTransport)
set(USE_TLS      ON  CACHE BOOL "" FORCE)
set(USE_MBED_TLS ON  CACHE BOOL "" FORCE)
set(USE_ZLIB     OFF CACHE BOOL "" FORCE)
set(USE_TEST     OFF CACHE BOOL "" FORCE)
set(IXWEBSOCKET_INSTALL OFF CACHE BOOL "" FORCE)        # nothing here is installed
set(MBEDTLS_FOUND TRUE)                                  # skip IXWebSocket's find_package
set(MBEDTLS_INCLUDE_DIRS ${mbedtls_SOURCE_DIR}/include)
set(MBEDTLS_LIBRARIES ${MBEDTLS_LIBS})
FetchContent_Declare(ixwebsocket
  GIT_REPOSITORY https://github.com/machinezone/IXWebSocket.git
  GIT_TAG        v11.4.5
  GIT_SHALLOW    TRUE
)
FetchContent_MakeAvailable(ixwebsocket)
set(IX_DIR ${ixwebsocket_SOURCE_DIR}/ixwebsocket)
include(cmake/patch-ixwebsocket.cmake)
# set by IXWebSocket's find_package path, which is skipped above
target_compile_definitions(ixwebsocket PRIVATE IXWEBSOCKET_USE_MBED_TLS_MIN_VERSION_3)
set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)
if(WIN32)
  set(AGENT_PLATFORM  agent/windows.cpp agent/webset_win.cpp)
  file(READ setup/web-filter.ps1 WEB_FILTER_PS1)
  configure_file(cmake/web_filter_ps1.hpp.in ${CMAKE_BINARY_DIR}/gen/web_filter_ps1.hpp @ONLY)
  set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS setup/web-filter.ps1)
  set(SERVER_PLATFORM server/netinfo_win32.cpp)
elseif(APPLE)
  # macOS has no /proc; the server's netinfo (getifaddrs) works on both
  set(AGENT_PLATFORM  agent/macos.cpp)
  set(SERVER_PLATFORM server/netinfo_linux.cpp)
else()
  set(AGENT_PLATFORM  agent/linux.cpp)
  set(SERVER_PLATFORM server/netinfo_linux.cpp)
endif()
# screen capture for the agent (live viewing): gdi on windows, screencapturekit on macos, x11
# on linux, and grim (a program, looked up when viewing starts) in wayland sessions. without
# the x11 headers linux uses the stub: only wayland sessions can be viewed
set(AGENT_SCREEN agent/screen_stub.cpp)
set(AGENT_VIDEO  agent/video_stub.cpp)   # full-resolution view
set(AGENT_INPUT  agent/input_stub.cpp)   # remote mouse and keyboard
if(WIN32)
  set(AGENT_SCREEN agent/screen_win.cpp)
  set(AGENT_DESK   agent/desk_win.cpp agent/sound.cpp agent/sound_win.cpp agent/tray_win.cpp agent/app.rc agent/lock_win.cpp agent/draw_win.cpp agent/show_win.cpp agent/block.cpp agent/block_win.cpp agent/focus.cpp agent/focus_win.cpp agent/launch_win.cpp agent/trash_win.cpp agent/events_win.cpp agent/look_win.cpp)
  set(AGENT_INPUT  agent/input_win.cpp agent/screens_win.cpp)
  # the full-resolution view needs the media foundation headers (visual studio has them, an
  # old mingw may not)
  include(CheckCXXSourceCompiles)
  set(CMAKE_REQUIRED_DEFINITIONS -DWIN32_LEAN_AND_MEAN)
  check_cxx_source_compiles("
    #include <windows.h>
    #include <d3d11.h>
    #include <dxgi1_2.h>
    #include <mfapi.h>
    #include <mftransform.h>
    #include <strmif.h>
    #include <codecapi.h>
    #include <wrl/client.h>
    int main() {Microsoft::WRL::ComPtr<IDXGIOutputDuplication> d; GUID g=CODECAPI_AVEncVideoForceKeyFrame; return d||g.Data1==1;}"
    HAVE_MF_VIDEO)
  unset(CMAKE_REQUIRED_DEFINITIONS)
  if(HAVE_MF_VIDEO)
    set(AGENT_VIDEO agent/video_win.cpp)
  else()
    message(WARNING "Media Foundation headers not found: no full-resolution view")
  endif()
elseif(APPLE)
  set(AGENT_SCREEN agent/screen_mac.mm)
  set(AGENT_DESK   agent/desk_posix.cpp agent/sound.cpp agent/sound_mac.cpp agent/banner_mac.mm agent/tray_mac.mm agent/quit_mac.mm agent/focus.cpp agent/focus_mac.mm agent/lock_posix.cpp agent/lock_mac.mm agent/draw_posix.cpp agent/draw_mac.mm agent/show_posix.cpp agent/show_mac.mm agent/block.cpp agent/block_posix.cpp agent/launch_posix.cpp agent/events_posix.cpp agent/look_posix.cpp)
  set(AGENT_VIDEO  agent/video_mac.mm)
  set(AGENT_INPUT  agent/input_mac.cpp agent/screens_mac.cpp)
  # objective-c++ for these files only: enable_language(OBJCXX) would also turn glfw's .m
  # files (server_gui) into objective-c++, which they do not compile as
  set_source_files_properties(agent/screen_mac.mm agent/video_mac.mm agent/banner_mac.mm agent/tray_mac.mm agent/lock_mac.mm agent/draw_mac.mm agent/show_mac.mm agent/quit_mac.mm agent/focus.cpp agent/focus_mac.mm PROPERTIES LANGUAGE CXX
    COMPILE_OPTIONS "-xobjective-c++;-fobjc-arc")
else()
  set(AGENT_DESK   agent/desk_posix.cpp agent/sound.cpp agent/sound_linux.cpp agent/tray_linux.cpp agent/screen_wayland.cpp agent/lock_posix.cpp agent/lock_linux.cpp agent/focus.cpp agent/focus_linux.cpp agent/draw_posix.cpp agent/draw_linux.cpp agent/show_posix.cpp agent/show_linux.cpp agent/block.cpp agent/block_posix.cpp agent/launch_posix.cpp agent/events_posix.cpp agent/look_posix.cpp)
endif()
if(NOT WIN32 AND NOT APPLE)
  find_package(X11)
  if(X11_FOUND)
    set(AGENT_SCREEN agent/screen_x11.cpp)
  else()
    message(WARNING "X11 development files not found (Debian/Ubuntu: libx11-dev): X11 sessions cannot be viewed")
  endif()
  # full-resolution view, mouse and keyboard: libavcodec encodes; wayland sessions need
  # wayland-client, wayland-scanner and xkbcommon, x11 sessions a few small x libraries
  find_package(PkgConfig)
  if(PKG_CONFIG_FOUND)
    pkg_check_modules(AV     IMPORTED_TARGET libavcodec>=58.134 libavutil)
    pkg_check_modules(WLC    IMPORTED_TARGET wayland-client xkbcommon)
    pkg_check_modules(XFULL  IMPORTED_TARGET x11 xext xfixes xrandr xtst)
    pkg_check_modules(PANGO  IMPORTED_TARGET pangocairo)   # the teacher's words on the lock
  endif()
  if(PKG_CONFIG_FOUND)
    pkg_check_modules(GIO    IMPORTED_TARGET gio-2.0)      # the icon in the tray
  endif()
  if(NOT GIO_FOUND)
    message(WARNING "gio not found (Debian/Ubuntu: libglib2.0-dev): no \"Ask the teacher\" icon in the tray")
  endif()
  find_program(WAYLAND_SCANNER wayland-scanner)
  set(AGENT_FULL_LIBS)
  if(AV_FOUND AND WLC_FOUND AND WAYLAND_SCANNER)
    list(APPEND AGENT_FULL agent/wayland_link.cpp agent/feed_wayland.cpp)
    list(APPEND AGENT_FULL_INPUT agent/input_wayland.cpp)
    list(APPEND AGENT_FULL_LIBS PkgConfig::WLC)
    list(APPEND AGENT_FULL_DEFS HAVE_WAYLAND_FEED)
    set(WL_GEN ${CMAKE_BINARY_DIR}/protocols)
    file(MAKE_DIRECTORY ${WL_GEN})
    foreach(p wlr-screencopy-unstable-v1 wlr-virtual-pointer-unstable-v1 virtual-keyboard-unstable-v1 ext-session-lock-v1 wlr-layer-shell-unstable-v1)
      set(xml ${CMAKE_SOURCE_DIR}/protocols/${p}.xml)
      add_custom_command(OUTPUT ${WL_GEN}/${p}.c ${WL_GEN}/${p}-client-protocol.h
        COMMAND ${WAYLAND_SCANNER} client-header ${xml} ${WL_GEN}/${p}-client-protocol.h
        COMMAND ${WAYLAND_SCANNER} private-code ${xml} ${WL_GEN}/${p}.c
        DEPENDS ${xml})
      list(APPEND AGENT_FULL ${WL_GEN}/${p}.c ${WL_GEN}/${p}-client-protocol.h)
    endforeach()
  endif()
  if(AV_FOUND AND XFULL_FOUND)
    list(APPEND AGENT_FULL agent/feed_x11.cpp)
    list(APPEND AGENT_FULL_INPUT agent/input_x11.cpp)
    list(APPEND AGENT_FULL_LIBS PkgConfig::XFULL)
    list(APPEND AGENT_FULL_DEFS HAVE_X11_FEED)
  endif()
  if(AGENT_FULL)
    list(APPEND AGENT_FULL_LIBS PkgConfig::AV)
    if(PANGO_FOUND)
      list(APPEND AGENT_FULL_LIBS PkgConfig::PANGO)
      list(APPEND AGENT_FULL_DEFS HAVE_PANGO)
    else()
      message(WARNING "pangocairo not found (Debian/Ubuntu: libpango1.0-dev): a locked screen cannot show the teacher's message")
    endif()
    set(AGENT_VIDEO agent/video_linux.cpp agent/screens_linux.cpp ${AGENT_FULL})
    set(AGENT_INPUT agent/input_linux.cpp ${AGENT_FULL_INPUT})
    message(STATUS "Full-resolution view: ${AGENT_FULL_DEFS}")
  else()
    message(WARNING "No full-resolution view or remote control: needs libavcodec, and either "
      "wayland-client + xkbcommon or the x11 libraries (README, \"Full-resolution view\")")
  endif()
endif()
# warning flags: GCC / Clang / MinGW use -Wall -Wextra, Visual Studio's cl.exe does not know them.
# cl.exe also needs /utf-8 (the Thai strings are UTF-8) and NOMINMAX (windows.h defines
# min/max macros that break std::min / std::max).
if(MSVC)
  set(WARN_FLAGS /W4)
  add_compile_options(/utf-8)
  add_compile_definitions(NOMINMAX)
else()
  set(WARN_FLAGS -Wall -Wextra)
endif()
add_executable(agent
  agent/main.cpp
  agent/metric.cpp
  agent/pin.cpp
  agent/keystore.cpp
  agent/autostart.cpp
  agent/receive.cpp
  agent/netid.cpp
  agent/look.cpp
  agent/aiuse.cpp
  agent/page.cpp
  agent/page_html.cpp
  common/updater.cpp
  common/filer.cpp
  common/tlspin.cpp
  common/keys.cpp
  common/exedir.cpp
  agent/stream.cpp
  agent/remote.cpp
  agent/screens.cpp
  agent/lock_draw.cpp
  agent/draw.cpp
  agent/show.cpp
  ${AGENT_VIDEO}
  ${AGENT_INPUT}
  ${AGENT_SCREEN}
  ${AGENT_DESK}
  ${AGENT_PLATFORM}
)
target_link_libraries(agent PRIVATE ixwebsocket ${MBEDTLS_LIBS})
target_include_directories(agent PRIVATE ${CMAKE_SOURCE_DIR})
target_compile_options(agent PRIVATE ${WARN_FLAGS})
if(AGENT_SCREEN STREQUAL "agent/screen_x11.cpp")
  target_link_libraries(agent PRIVATE X11::X11)
endif()
if(GIO_FOUND)
  target_link_libraries(agent PRIVATE PkgConfig::GIO)
  target_compile_definitions(agent PRIVATE HAVE_GIO)
endif()
if(AGENT_FULL)
  target_link_libraries(agent PRIVATE ${AGENT_FULL_LIBS})
  target_compile_definitions(agent PRIVATE ${AGENT_FULL_DEFS})
  target_include_directories(agent PRIVATE ${CMAKE_BINARY_DIR}/protocols ${CMAKE_SOURCE_DIR}/agent)
endif()
if(APPLE)
  target_link_libraries(agent PRIVATE "-framework Foundation" "-framework CoreGraphics" "-framework ScreenCaptureKit"
    "-framework CoreMedia" "-framework CoreVideo" "-framework VideoToolbox" "-framework AppKit"
    "-framework ApplicationServices" "-framework IOKit" "-framework QuartzCore" "-framework CoreAudio")
endif()
if(WIN32)
  target_include_directories(agent PRIVATE ${CMAKE_BINARY_DIR}/gen)
  target_link_libraries(agent PRIVATE pdh setupapi iphlpapi ws2_32 advapi32 gdi32 user32
    d3d11 dxgi mfplat mfuuid ole32 oleaut32 winmm version wtsapi32 wevtapi dwmapi windowscodecs)
endif()

# website guard: a windows service that writes the blocked websites into the browsers' policies
if(WIN32)
  add_executable(guard guard/main.cpp agent/pin.cpp common/tlspin.cpp)
  target_link_libraries(guard PRIVATE ${MBEDTLS_LIBS} ws2_32 advapi32 crypt32 iphlpapi)
  target_include_directories(guard PRIVATE ${CMAKE_SOURCE_DIR})
  target_compile_options(guard PRIVATE ${WARN_FLAGS})
  add_dependencies(agent guard)              # the agent installs it from beside itself
  if(MINGW)
    target_link_options(guard PRIVATE -static)
  endif()
endif()

# helper: a service with full rights on a student pc, for the remote terminal
if(WIN32)
  set(HELPER_PLATFORM helper/term_win.cpp helper/service_win.cpp helper/install_win.cpp helper/periph_win.cpp helper/prog_win.cpp)
else()
  set(HELPER_PLATFORM helper/term_posix.cpp helper/service_posix.cpp helper/install_posix.cpp helper/periph_posix.cpp helper/prog_posix.cpp)
endif()
add_executable(helper helper/main.cpp helper/install.cpp helper/docker.cpp helper/docker_make.cpp helper/shells.cpp ${HELPER_PLATFORM} agent/receive.cpp common/filer.cpp common/updater.cpp agent/pin.cpp agent/keystore.cpp common/tlspin.cpp common/keys.cpp common/exedir.cpp)
target_link_libraries(helper PRIVATE ixwebsocket ${MBEDTLS_LIBS})
target_include_directories(helper PRIVATE ${CMAKE_SOURCE_DIR})
target_compile_options(helper PRIVATE ${WARN_FLAGS})
if(WIN32)
  target_link_libraries(helper PRIVATE ws2_32 advapi32 netapi32 secur32 userenv wtsapi32 ole32 shell32)
elseif(NOT APPLE)
  target_link_libraries(helper PRIVATE util)
endif()
if(MINGW)
  target_link_options(helper PRIVATE -static)
endif()

add_executable(server
  server/main.cpp
  server/core.cpp
  server/alerts.cpp
  server/history.cpp
  common/exedir.cpp
  server/tlscert.cpp
  server/agentkeys.cpp
  server/auth.cpp
  server/outbox.cpp
  server/wake.cpp
  server/chat.cpp
  server/poll.cpp
  server/lesson.cpp
  server/works.cpp
  server/shots.cpp
  server/cases.cpp
  server/comply.cpp
  server/wear.cpp
  server/topo.cpp
  server/outnet.cpp
  server/monitor.cpp
  server/notify.cpp
  server/trends.cpp
  server/aiuse.cpp
  server/api.cpp
  server/inventory.cpp
  server/software.cpp
  server/dockjobs.cpp
  server/share.cpp
  server/updates.cpp
  common/updater.cpp
  server/webfilter.cpp
  server/webca.cpp
  server/timeline.cpp
  common/tlspin.cpp
  common/keys.cpp
  ${SERVER_PLATFORM}
)
# the command line for the api, and the server for ai agents
add_executable(inspector cli/main.cpp cli/client.cpp cli/mcp.cpp server/outnet.cpp common/tlspin.cpp common/keys.cpp)
target_link_libraries(inspector PRIVATE ${MBEDTLS_LIBS})
target_include_directories(inspector PRIVATE ${CMAKE_SOURCE_DIR})
target_compile_options(inspector PRIVATE ${WARN_FLAGS})
if(WIN32)
  target_link_libraries(inspector PRIVATE ws2_32 advapi32 crypt32 iphlpapi shell32)
endif()
if(MINGW)
  target_link_options(inspector PRIVATE -static)
endif()
target_link_libraries(server PRIVATE ixwebsocket ${MBEDTLS_LIBS})
target_include_directories(server PRIVATE ${CMAKE_SOURCE_DIR})
target_compile_options(server PRIVATE ${WARN_FLAGS})
if(WIN32)
  target_link_libraries(server PRIVATE iphlpapi ws2_32 advapi32 crypt32)
endif()
if (MINGW)
  target_link_options(agent  PRIVATE -static)
  target_link_options(server PRIVATE -static)
endif()

#  server_gui: native window for the server (dear imgui + glfw + opengl 3)
# turn off with -DSERVER_GUI=OFF on machines without a desktop (linux needs x11/wayland dev packages)
option(SERVER_GUI "Build the server_gui window" ON)
if (SERVER_GUI)
  set(GLFW_BUILD_DOCS     OFF CACHE BOOL "" FORCE)
  set(GLFW_BUILD_TESTS    OFF CACHE BOOL "" FORCE)
  set(GLFW_BUILD_EXAMPLES OFF CACHE BOOL "" FORCE)
  set(GLFW_INSTALL        OFF CACHE BOOL "" FORCE)
  FetchContent_Declare(glfw
    GIT_REPOSITORY https://github.com/glfw/glfw.git
    GIT_TAG        3.4
    GIT_SHALLOW    TRUE
  )
  FetchContent_Declare(imgui
    GIT_REPOSITORY https://github.com/ocornut/imgui.git
    GIT_TAG        v1.91.8
    GIT_SHALLOW    TRUE
  )
  FetchContent_MakeAvailable(glfw imgui)
  find_package(OpenGL REQUIRED)

  # noto sans + noto sans thai (sil ofl 1.1), downloaded once and compiled into the binary
  set(FONT_DIR ${CMAKE_BINARY_DIR}/fonts)
  set(FONT_BASE https://github.com/notofonts/notofonts.github.io/raw/main/fonts)
  set(FONT_LIST
    "font_latin_reg|NotoSans/hinted/ttf/NotoSans-Regular.ttf"
    "font_latin_bold|NotoSans/hinted/ttf/NotoSans-Bold.ttf"
    "font_thai_reg|NotoSansThai/hinted/ttf/NotoSansThai-Regular.ttf"
    "font_thai_bold|NotoSansThai/hinted/ttf/NotoSansThai-Bold.ttf")
  set(FONT_CPP ${FONT_DIR}/fonts.cpp)
  if (NOT EXISTS ${FONT_CPP})
    set(out "// Generated by CMakeLists.txt from Noto fonts (SIL OFL 1.1). Do not edit.\n")
    foreach (entry ${FONT_LIST})
      string(REPLACE "|" ";" parts ${entry})
      list(GET parts 0 sym)
      list(GET parts 1 rel)
      get_filename_component(fname ${rel} NAME)
      set(ttf ${FONT_DIR}/${fname})
      if (NOT EXISTS ${ttf})
        message(STATUS "Downloading ${fname}")
        file(DOWNLOAD ${FONT_BASE}/${rel} ${ttf} STATUS st TLS_VERIFY ON)
        list(GET st 0 code)
        if (NOT code EQUAL 0)
          file(REMOVE ${ttf})
          message(FATAL_ERROR "Could not download ${fname}: ${st}")
        endif()
      endif()
      file(READ ${ttf} hex HEX)
      file(SIZE ${ttf} n)
      string(REGEX REPLACE "([0-9a-f][0-9a-f])" "0x\\1," hex "${hex}")
      string(APPEND out "extern const unsigned char ${sym}[]={${hex}};\nextern const unsigned ${sym}_len=${n};\n")
    endforeach()
    file(WRITE ${FONT_CPP} "${out}")
  endif()

  add_executable(server_gui
    server/gui/main.cpp
    server/core.cpp
    server/alerts.cpp
    server/history.cpp
    common/exedir.cpp
    server/tlscert.cpp
    server/agentkeys.cpp
    server/auth.cpp
    server/outbox.cpp
    server/wake.cpp
    server/chat.cpp
    server/poll.cpp
    server/lesson.cpp
    server/works.cpp
    server/shots.cpp
    server/cases.cpp
    server/comply.cpp
    server/wear.cpp
  server/topo.cpp
  server/outnet.cpp
  server/monitor.cpp
  server/notify.cpp
  server/trends.cpp
  server/aiuse.cpp
  server/api.cpp
  server/inventory.cpp
  server/software.cpp
  server/dockjobs.cpp
  server/share.cpp
    server/updates.cpp
    common/updater.cpp
    server/webfilter.cpp
  server/webca.cpp
  server/timeline.cpp
    common/tlspin.cpp
    common/keys.cpp
    ${SERVER_PLATFORM}
    ${FONT_CPP}
    ${imgui_SOURCE_DIR}/imgui.cpp
    ${imgui_SOURCE_DIR}/imgui_draw.cpp
    ${imgui_SOURCE_DIR}/imgui_tables.cpp
    ${imgui_SOURCE_DIR}/imgui_widgets.cpp
    ${imgui_SOURCE_DIR}/backends/imgui_impl_glfw.cpp
    ${imgui_SOURCE_DIR}/backends/imgui_impl_opengl3.cpp
  )
  target_include_directories(server_gui PRIVATE ${CMAKE_SOURCE_DIR} ${imgui_SOURCE_DIR} ${imgui_SOURCE_DIR}/backends)
  target_link_libraries(server_gui PRIVATE ixwebsocket glfw OpenGL::GL ${MBEDTLS_LIBS})
  if (WIN32)
    target_link_libraries(server_gui PRIVATE iphlpapi ws2_32 shell32 advapi32 crypt32)
    if (MSVC)
      # no console window behind the GUI; keep main() as the entry point
      set_target_properties(server_gui PROPERTIES WIN32_EXECUTABLE ON)
      target_link_options(server_gui PRIVATE /ENTRY:mainCRTStartup)
    endif()
    if (MINGW)
      # no console window behind the gui; mingw's runtime still calls main()
      set_target_properties(server_gui PROPERTIES WIN32_EXECUTABLE ON)
      target_link_options(server_gui PRIVATE -static)
    endif()
  endif()
endif()
