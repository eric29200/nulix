#!/bin/sh

# start a terminal, then the window manager (leaving it stops X)
xterm -geometry 80x24+100+100 &
exec twm
