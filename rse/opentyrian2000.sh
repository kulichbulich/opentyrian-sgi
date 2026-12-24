#!/bin/sh
# Start OpenTyrian2000. The game keeps its settings and saved games in
# $XDG_CONFIG_HOME/opentyrian2000 or $HOME/.config/opentyrian2000. It creates only
# the last directory of that path itself, and IRIX has no ~/.config.
if [ -n "$XDG_CONFIG_HOME" ]; then
    conf="$XDG_CONFIG_HOME/opentyrian2000"
elif [ -n "$HOME" ]; then
    conf="$HOME/.config/opentyrian2000"
else
    conf=.
fi
[ -d "$conf" ] || mkdir -p "$conf"
[ -f "$conf/opentyrian.cfg" ] ||
    cp "@GAMEDIR@/config/opentyrian-B-2x-center.cfg" "$conf/opentyrian.cfg"

# IRIX's own X11, OpenGL and audio libraries, also when the SGUG environment
# puts /usr/sgug/lib32 first
LD_LIBRARYN32_PATH=/usr/lib32:/lib32
export LD_LIBRARYN32_PATH

exec "@LIBEXECDIR@/opentyrian2000.bin" "$@"
