#!/bin/sh
# Menu tile for Freedom Radio.
#
# The Store package installs this to /data/store/tiles/FreedomRadio.sh. Copy it there
# yourself only when installing by hand.
#
# It does nothing but start the launcher in the app folder: the launcher sets up the
# library path for libmpv and the private data folder, then execs bin/freedom-radio.
D=/data/store/apps/freedom-radio
exec "$D/launch.sh" "$@"
