sim: sim.c ../src/button_core.c ../src/nonce.c ../include/button_core.h ../include/nonce.h
	gcc -O1 -I../include -Wall -Wextra -o sim sim.c ../src/button_core.c ../src/nonce.c -lm
test: sim
	./sim
