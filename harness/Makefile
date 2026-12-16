sim: sim.c ../src/button_core.c ../src/nonce.c ../include/button_core.h ../include/nonce.h
	gcc -O1 -I../include -Wall -Wextra -o sim sim.c ../src/button_core.c ../src/nonce.c -lm
hang: hang.c ../src/button_core.c ../include/button_core.h
	gcc -O1 -I../include -Wall -Wextra -o hang hang.c ../src/button_core.c ../src/nonce.c -lm
test: sim hang
	./sim
	./hang
	../tools/wdg_audit.sh
# CPU side of the hung-state cases on real Cortex-M0+ code (needs python3 with unicorn + capstone, arm-none-eabi-gcc):
test-m0: 
	python3 hang_m0.py
