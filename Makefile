CXX = g++
CXXFLAGS = -std=c++17 -Wall -Wextra -pthread

all: dockyard

dockyard: dockyard.cpp sync.h
	$(CXX) $(CXXFLAGS) dockyard.cpp -o dockyard

clean:
	rm -f dockyard

.PHONY: all clean

