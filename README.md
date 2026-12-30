ueberzug-xc
===========
![ueberzug-xc screenshot](screenshot.jpg)

A lightweight, high-performance X11 image drawing tool written in pure C.
It acts as a drop-in replacement for the original Ueberzug tool.


Dependencies
------------
Only the X11 development library (libX11) is required.


Installation
------------
Build the binary:

	make

Install it along with a `ueberzug` symlink into `/usr/local/bin`:

	sudo make install

To customize the compiler, paths, or flags, edit `config.mk` before building.


Usage
-----
The program reads JSON commands, one per line, from stdin or from a FIFO given as the first argument:

	ueberzug-xc /tmp/lf-ueberzug-pipe

Running it without an argument, or with `layer` (ranger-style), reads stdin.


Integration with Ranger
-----------------------
The `ueberzug` symlink works with Ranger without any wrapper scripts.
Enable the `ueberzug` preview method in `~/.config/ranger/rc.conf`:

	set preview_images true
	set preview_images_method ueberzug


Integration with lf
-------------------
The `scripts/lf/` directory contains the `lfrc`, `preview` and `cleaner` files. 
Link them into your lf configuration directory:

	mkdir -p ~/.config/lf
	ln -sf "$PWD/scripts/lf/lfrc"    ~/.config/lf/lfrc
	ln -sf "$PWD/scripts/lf/preview" ~/.config/lf/preview
	ln -sf "$PWD/scripts/lf/cleaner" ~/.config/lf/cleaner

The `lfrc` starts `ueberzug-xc` with the FIFO path `/tmp/lf-ueberzug-pipe` and stops it on quit.


Other file managers
-------------------
Integration with yazi and nnn works, but window coordinates and rendering
can be a bit quirky. The issue is known; a fix is not scheduled. 
With nnn inside tmux, the preview can end up at the
wrong position


Using inside tmux
-----------------
`ueberzug-xc` relies on X11 window placement via `WINDOWID`, so the
environment variables must be forwarded into new panes and windows.
Add this line to `~/.tmux.conf`:

	set -g update-environment "DISPLAY WINDOWID XAUTHORITY"

Panes that already exist keep their old `WINDOWID`; open a new pane
after changing the setting.
