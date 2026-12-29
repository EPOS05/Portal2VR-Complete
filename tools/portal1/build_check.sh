#!/bin/sh
# Compile check of the mod's own sources with MinGW (Linux or MSYS2), for both games. The release DLL is still built
# with Visual Studio; this only catches mistakes early. Run from the repository root.
set -e
tmp=$(mktemp -d)
for h in Windows.h Psapi.h Shlobj.h Shellapi.h; do echo "#include <$(echo $h | tr A-Z a-z)>" > "$tmp/$h"; done
INC="-I$tmp -IL4D2VR -IL4D2VR/sdk -IL4D2VR/menu -Idxvk/include -Idxvk/include/openvr -Idxvk/include/vulkan \
 -Ithirdparty/openvr/include -Ithirdparty/minhook/include -Idxvk/src -Idxvk/src/d3d9"
failed=0
for game in PORTAL2 PORTAL1; do
  def=""; hooks=L4D2VR/hooks.cpp
  if [ $game = PORTAL1 ]; then def=-DP2VR_PORTAL1; hooks=L4D2VR/portal1/hooks_portal1.cpp; fi
  for f in L4D2VR/dllmain.cpp L4D2VR/game.cpp $hooks L4D2VR/vr.cpp L4D2VR/vr_settings.cpp L4D2VR/vgui_abi.cpp; do
    if i686-w64-mingw32-g++ -std=c++17 -fsyntax-only -fpermissive -w -msse2 $def $INC $f 2>"$tmp/err"; then
      echo "ok    $game $f"
    else
      echo "FAIL  $game $f"; grep -m5 error "$tmp/err"; failed=1
    fi
  done
done
# Inside a Hooks member, a name the class also declares wins over the one in hooks_portal1.cpp: Visual Studio then
# fails to link, or a hook is silently stored in the wrong variable.
if i686-w64-mingw32-g++ -std=c++17 -c -fpermissive -w -msse2 -DP2VR_PORTAL1 $INC L4D2VR/portal1/hooks_portal1.cpp -o "$tmp/p1.o" \
   && ! i686-w64-mingw32-nm -C "$tmp/p1.o" | grep -E 'Hooks::(d|hk)[A-Z]'; then
  echo "ok    PORTAL1 hook names"
else
  echo "FAIL  PORTAL1 hook names"; failed=1
fi
rm -rf "$tmp"
exit $failed
