# Starting a project

How to turn a copy of this template into your own firmware, from an empty
directory to a board blinking an LED. The full command list is in the
repository's `README.md`; this page is the path through it.

## 1. Copy the template

Clone it (or use it as a GitHub template) under your project's name, and cut the
link to the template's history if you do not want it:

```sh
git clone git@github.com:5alv1/stm32-fw.git my_project
cd my_project
rm -rf .git && git init && git add -A && git commit -m "Start from stm32-fw"
```

Keeping the original `origin` instead lets you pull later template changes with
`git pull`; expect merge conflicts in files you changed.

## 2. Install the tools

On Debian/Ubuntu:

```sh
sudo apt install make python3 python3-venv git gcc-arm-none-eabi openocd gdb-multiarch
sudo cp tools/udev/60-stm32-fw.rules /etc/udev/rules.d/
sudo udevadm control --reload && sudo udevadm trigger
sudo usermod -aG dialout $USER      # serial console; log out and back in
```

Other systems: "Requirements" in `README.md`. When something is missing,
`./fw doctor` says what and prints the fix.

## 3. Pick your board

```sh
./fw boards                         # TZ in the list = TrustZone-capable
./fw use nucleo_f030r8              # stored in fw.env (not committed)
./fw vendor                         # .venv, CMSIS and this board's device headers
```

`fw vendor` is the only step besides `fw lib` that uses the network.
Add `--tz` to `fw use` for the TrustZone build on the L5 and G5
(see [TrustZone](trustzone.md)).

If your PCB is not in the list, copy the nearest board and edit it:

```sh
./fw new-board my_board --from nucleo_f030r8
```

Then set the chip, memory, crystal, console and pin table, as described under
"Adding a board" in `README.md`.

## 4. Build, flash, watch

```sh
./fw build
./fw flash
./fw monitor                        # Ctrl-] quits
```

You should see the banner with the board name and clock on the serial console,
and the user LED blinking twice a second. If you get nothing or garbage, run
`./fw doctor`, then check the clock was reached and the console's pin and AF.

## 5. Make it yours

| Where | What to do |
|---|---|
| `app/nonsecure/main.c` | Replace the example. Every `.c` file in this directory is built, so add yours beside it. Without TrustZone it is the whole firmware. |
| `app/config.h` | Settings (`CFG_*`): clock, console baud rate, buffers. Checked at compile time. |
| `boards/<board>/board.h` | Pins for your wiring: one line in `BOARD_PINS` gives you `PIN_<NAME>`; `pins_init()` sets up the AF ones, and you call `gpio_config()` for LEDs and buttons. See [GPIO](gpio.md). |
| `app/secure/` | Only for TrustZone builds. |

Include `fw.h` and use the drivers from this reference: [Basics](basics.md) first,
then the page for each peripheral. Application code does not touch registers.

Reusable code from other git repositories goes in as libraries:

```sh
./fw lib add git@example.com:me/ssd1306.git --ref v1.0
```

Commit `fw.libs`; `libs/` is rebuilt on any machine with `./fw lib sync`.

## 6. Document and check

```sh
./fw docs new                       # writes docs/index.md for your project
./fw docs build                     # HTML in docs/html/
tools/selfcheck.sh --quick          # build and host tests while you edit
```

`docs/index.md` is yours: write your hardware, wiring and design there, and keep
this `hal/` folder next to it so your pages can link to the drivers. Before you
call a change done, run `tools/selfcheck.sh`; it must end with
`ALL CHECKS PASSED`.

## 7. Editor and debugger

`./fw use` also writes `compile_commands.json` and `.vscode/launch.json` for the
selected board. `./fw debug` starts a GDB server and attaches your debugger.
Working over SSH is covered in `README.md` ("Working on a remote machine").
