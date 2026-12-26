DIR="$(cd "$(dirname "$0")" && pwd)"
cd "$DIR/R36SelController"

SELECTED_DEVICE=$(./R36SelController)
if [ -n "$SELECTED_DEVICE" ]; then
  export SDL_GAMECONTROLLER_IGNORE_DEVICES_EXCEPT="$SELECTED_DEVICE"
fi

cd -

