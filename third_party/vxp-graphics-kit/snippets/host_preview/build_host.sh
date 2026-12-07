#!/bin/sh
# Dựng bản PC (gcc/g++) từ chính src/main.c + VxpSoft3D.cpp của VXPEngine, dùng stub MRE.
Y=${1:?cần đường dẫn repo VXPEngine}
H=$(cd "$(dirname "$0")/../.." && pwd)
C=$Y/engine/coremre
g++ -O2 -x c++ -fpermissive -w -I$H/scripts/host_preview/stubs -I$H/src -I$C/include -c $C/src/graphics/VxpSoft3D.cpp -o soft3d.o
gcc -O2 -w -std=gnu99 -I$H/scripts/host_preview/stubs -I$H/src -I$C/include -c $H/src/main.c -o main_host.o
gcc -O2 -w -std=gnu99 -I$H/scripts/host_preview/stubs -c $H/scripts/host_preview/host_main.c -o host_main.o
# Thêm -fsanitize=address,undefined vào các lệnh gcc/g++ trên để kiểm tra tràn bộ nhớ.
g++ main_host.o host_main.o soft3d.o -o host_test
