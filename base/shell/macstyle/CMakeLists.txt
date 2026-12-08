add_executable(macstyle macstyle.cpp)
set_module_type(macstyle win32gui UNICODE)
add_importlibs(macstyle advapi32 user32 gdi32 shell32 kernel32)
add_cd_file(TARGET macstyle DESTINATION reactos/system32 FOR all)
