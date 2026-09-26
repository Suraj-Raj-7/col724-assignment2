CXX      = g++
CXXFLAGS = -std=c++17 -O2 -Wall -Wextra -pthread -Ithird_party -Isrc
LDFLAGS  = -pthread
BUILD    = build

SERVER_OBJS = $(BUILD)/server.o $(BUILD)/config.o $(BUILD)/net.o $(BUILD)/sched_queue.o $(BUILD)/metrics.o
CLIENT_OBJS = $(BUILD)/client.o $(BUILD)/config.o $(BUILD)/net.o

all: server client

server: $(SERVER_OBJS)
	$(CXX) $(CXXFLAGS) -o $@ $^ $(LDFLAGS)

client: $(CLIENT_OBJS)
	$(CXX) $(CXXFLAGS) -o $@ $^ $(LDFLAGS)

# json.hpp is big, so config.cpp is compiled once into its own object file
$(BUILD)/%.o: src/%.cpp | $(BUILD)
	$(CXX) $(CXXFLAGS) -c -o $@ $<

$(BUILD):
	mkdir -p $(BUILD)

clean:
	rm -rf $(BUILD) server client

.PHONY: all clean
