# make          build the benchmark and the tests
# make test     run the unit tests
# make bench    run the benchmark against malloc/free
CXXFLAGS ?= -O2 -Wall -Wextra -std=c++11
CPPFLAGS += -Iinclude

ifeq ($(OS),Windows_NT)
  EXE := .exe
  RM  := del /Q
else
  EXE :=
  RM  := rm -f
endif

BENCH := benchmark$(EXE)
TESTS := test_buddy$(EXE)

all: $(BENCH) $(TESTS)

$(BENCH): bench/benchmark.cpp src/buddy.cpp include/buddy.h
	$(CXX) $(CPPFLAGS) $(CXXFLAGS) -o $@ bench/benchmark.cpp src/buddy.cpp

$(TESTS): tests/test_buddy.cpp src/buddy.cpp include/buddy.h
	$(CXX) $(CPPFLAGS) $(CXXFLAGS) -o $@ tests/test_buddy.cpp src/buddy.cpp

test: $(TESTS)
	./$(TESTS)

bench: $(BENCH)
	./$(BENCH)

clean:
	$(RM) $(BENCH) $(TESTS)

.PHONY: all test bench clean
