sim: sim.c ../src/button_core.c ../include/button_core.h
	gcc -O1 -I../include -Wall -Wextra -o sim sim.c ../src/button_core.c -lm
test: sim
	./sim
