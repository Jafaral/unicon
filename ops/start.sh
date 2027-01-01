#!/bin/sh
# start.sh TREE...: what starting a program costs: the DLLs one by one, and
# iconx of each tree
here=$(cd "$(dirname "$0")" && pwd); mkdir -p start; cd start
gcc -O2 -o spawn.exe $here/spawn.c || exit 1
mk() { printf '#include <windows.h>\n%s\nint main(void){return 0;}\n' "$3" > $1.c; gcc -O1 -o $1.exe $1.c $2 && P="$P ./$1.exe"; }
imp() { echo "__declspec(dllimport) void $1(void); void *volatile p; __attribute__((constructor)) static void c(void) { p = (void*)$1; }"; }
P=
mk none "" ""
mk user32 "-luser32" "void *volatile p; __attribute__((constructor)) static void c(void){p=(void*)MessageBeep;}"
mk gdi32 "-lgdi32" "void *volatile p; __attribute__((constructor)) static void c(void){p=(void*)DeleteObject;}"
mk comdlg32 "-lcomdlg32" "#include <commdlg.h>
void *volatile p; __attribute__((constructor)) static void c(void){p=(void*)GetOpenFileNameA;}"
mk opengl32 "-lopengl32" "void *volatile p; __attribute__((constructor)) static void c(void){p=(void*)wglGetCurrentDC;}"
mk winmm "-lwinmm" "void *volatile p; __attribute__((constructor)) static void c(void){p=(void*)mciSendStringA;}"
mk odbc32 "-lodbc32" "$(imp SQLAllocHandle)"
mk iphlpapi "-liphlpapi" "$(imp GetAdaptersAddresses)"
mk crypt32 "-lcrypt32" "void *volatile p; __attribute__((constructor)) static void c(void){p=(void*)CertCloseStore;}"
mk ws2_32 "-lws2_32" "void *volatile p; __attribute__((constructor)) static void c(void){p=(void*)WSAStartup;}"
./spawn.exe $P $P
cd ..
for t in "$@"; do objdump -p $t/bin/iconx.exe | grep "DLL Name" | tr '\n' ' '; echo; done
for t in "$@"; do (cd ops.$t && ../start/spawn.exe "./ops.exe -quit" "../$t/bin/iconx.exe") > /dev/null 2>&1; (cd ops.$t && ../start/spawn.exe "./ops.exe -quit" 2>&1 | grep ms); done
gcc -O2 -o micro.exe $here/micro.c -lws2_32 -lpthread && ./micro.exe
