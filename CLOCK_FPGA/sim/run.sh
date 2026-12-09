#!/bin/sh
# Runs the CLOCK benches against the model: python3 (numpy, Pillow) and Verilator 5 (default)
# or Icarus 12.
#   G4S=/path/to/G4S sim/run.sh [icarus]
# G4S is the GPU project: its sim/sdram_model.v, sim/async_fifo_model.v and fpga/SDRAM_ctrl.v.
set -e
cd "$(dirname "$0")"
G4S=${G4S:-../../G4S}
SDRAM="$G4S/sim/sdram_model.v $G4S/fpga/SDRAM_ctrl.v"
FIFO="$G4S/sim/async_fifo_model.v"
SIM=${1:-verilator}
mkdir -p obj

build() {   # top, sources...
    top=$1; shift
    if [ "$SIM" = icarus ]; then
        iverilog -g2005 -o obj/$top.vvp "$@"
    else
        verilator --binary -j 0 --timing -Wno-fatal -Wno-lint -Wno-style -Wno-PINCONNECTEMPTY -Wno-INITIALDLY \
            --top-module $top "$@" -Mdir obj/$top -o $top > obj/$top.log
    fi
}
run() {     # top, plusargs...
    top=$1; shift
    if [ "$SIM" = icarus ]; then vvp -n obj/$top.vvp "$@"; else ./obj/$top/$top "$@"; fi
}

echo "== vectors (model)"
python3 gen_pix.py v_pix43 0
python3 gen_pix.py v_pix169 1
python3 gen_text.py v_text
python3 gen_sys.py v_sys 0
python3 gen_sys.py v_sys_fail 1

echo "== tb_pix: every pixel of a frame"
build tb_pix tb_pix.v ../CLOCK.v $FIFO
run tb_pix +dir=v_pix43 | grep wrong
run tb_pix +dir=v_pix169 | grep wrong

echo "== tb_text: the text canvas"
build tb_text tb_text.v ../CLOCK.v $FIFO
for c in $(cat v_text/cases.txt); do run tb_text +dir=v_text/$c | grep wrong; done

echo "== tb_clock: CLOCK, SDRAM_ctrl and the SDRAM model, frame by frame"
build tb_clock tb_clock.v ../CLOCK.v $SDRAM $FIFO
run tb_clock +dir=v_sys | grep -v finish
run tb_clock +dir=v_sys_fail +fail | grep -v finish
