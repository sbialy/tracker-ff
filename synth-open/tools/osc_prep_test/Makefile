# host test of the Prepare for Oscillator code (core/effector/osc_prep.cpp)
EFF := ../../../core/effector
osc_prep_test: osc_prep_test.cpp $(EFF)/osc_prep.cpp $(EFF)/osc_prep.h
	c++ -std=c++17 -O2 -Wall -Wextra -Werror -I$(EFF) -o $@ osc_prep_test.cpp $(EFF)/osc_prep.cpp
test: osc_prep_test
	./osc_prep_test
.PHONY: test
