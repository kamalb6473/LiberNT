add_executable(finder finder.cpp)
set_module_type(finder win32gui UNICODE)
add_importlibs(finder shell32 user32 gdi32 kernel32 comctl32)
add_cd_file(TARGET finder DESTINATION reactos/system32 FOR all)

add_executable(macstyle macstyle.cpp)
set_module_type(macstyle win32gui UNICODE)
add_importlibs(macstyle advapi32 user32 gdi32 shell32 kernel32)
add_cd_file(TARGET macstyle DESTINATION reactos/system32 FOR all)

add_executable(shellswitch shellswitch.cpp)
set_module_type(shellswitch win32gui UNICODE)
add_importlibs(shellswitch advapi32 user32 gdi32 kernel32)
add_cd_file(TARGET shellswitch DESTINATION reactos/system32 FOR all)
