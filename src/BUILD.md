# Build

MinGW-w64 (Linux or MSYS2) + [MinHook](https://github.com/TsudaKageyu/minhook) (BSD 2-Clause):

```sh
git clone https://github.com/TsudaKageyu/minhook /tmp/mh
for f in buffer hook trampoline; do x86_64-w64-mingw32-gcc -O2 -c /tmp/mh/src/$f.c -I/tmp/mh/include -o mh_$f.o; done
x86_64-w64-mingw32-gcc -O2 -c /tmp/mh/src/hde/hde64.c -I/tmp/mh/include -o mh_hde64.o
x86_64-w64-mingw32-g++ -O2 -std=c++17 -shared -static -s -I/tmp/mh/include main.cpp ini_data.cpp mh_*.o -o FISTStutterFix.asi -lwinmm -lpsapi -ldbghelp -ldxguid
```

The `.inc` files are included by `main.cpp`. Offsets are for the Steam build 1.200.002 (exe timestamp 0x63648FAE).

`src/` is 1.21.3 (Full Ray Tracing package). `src-1.19.0/` is 1.19.0 (No Ray Tracing package) and builds the same way.
