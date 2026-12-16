# host test of the Prepare for Oscillator code (core/effector/osc_prep.cpp). The signed overflow sanitizer traps an int32 square of a 16 bit
# difference (review 2.1 finding 4): the host compiler may widen such a product on its own, the firmware's 32 bit multiply wraps
EFF := ../../../core/effector
osc_prep_test: osc_prep_test.cpp $(EFF)/osc_prep.cpp $(EFF)/osc_prep.h Makefile
	c++ -std=c++17 -O2 -Wall -Wextra -Werror -fsanitize=signed-integer-overflow -fno-sanitize-recover=all -I$(EFF) -o $@ osc_prep_test.cpp $(EFF)/osc_prep.cpp
test: osc_prep_test
	./osc_prep_test
.PHONY: test
