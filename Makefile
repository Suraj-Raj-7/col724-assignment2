CXX      = g++
CXXFLAGS = -std=c++17 -O2 -Wall -Wextra -pthread -Ithird_party
LDFLAGS  = -pthread
BUILD    = build

all: server client

server: $(BUILD)/server.o $(BUILD)/config.o
	$(CXX) $(CXXFLAGS) -o $@ $^ $(LDFLAGS)

client: $(BUILD)/client.o $(BUILD)/config.o
	$(CXX) $(CXXFLAGS) -o $@ $^ $(LDFLAGS)

# json.hpp is big, so config.cpp is compiled once into its own object file
$(BUILD)/%.o: src/%.cpp src/config.h | $(BUILD)
	$(CXX) $(CXXFLAGS) -c -o $@ $<

$(BUILD):
	mkdir -p $(BUILD)

clean:
	rm -rf $(BUILD) server client

.PHONY: all clean
