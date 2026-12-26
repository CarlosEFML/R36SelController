rm -rf ./build
mkdir ./build

mkdir ./build/R36SelController
cp ./scripts/R36SelController.sh ./build/

gcc -std=c99 -O2 -Wall -Wextra \
    R36SelController.c \
    -o ./build/R36SelController/R36SelController \
    $(sdl2-config --cflags --libs)
