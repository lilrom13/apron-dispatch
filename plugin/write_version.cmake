# Writes version.txt for the X-Plane plugin.
# In dev builds (DEV=ON), appends an 8-char SHA-256 hash of the built .xpl binary
# so every code change is automatically detected by the installer without bumping VERSION.
if(DEV)
    file(SHA256 "${BIN}" XPL_SHA)
    string(SUBSTRING "${XPL_SHA}" 0 8 XPL_SHORT)
    set(VER_STR "${VER}-dev+${XPL_SHORT}")
else()
    set(VER_STR "${VER}")
endif()
file(WRITE "${OUT}" "${VER_STR}\n")
message(STATUS "Plugin version.txt -> ${VER_STR}")
