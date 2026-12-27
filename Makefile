CXX      := clang++
CXXFLAGS := -std=c++17 -O2 -Wall -Wextra
LDFLAGS  := -lsqlite3 -pthread
TARGET   := rest_server

HEADERS  := $(shell find src -name '*.hpp' -o -name '*.h')

.PHONY: all run clean test

all: $(TARGET)

$(TARGET): main.cpp $(HEADERS)
	$(CXX) $(CXXFLAGS) main.cpp $(LDFLAGS) -o $(TARGET)

run: $(TARGET)
	./$(TARGET)

test: $(TARGET)
	bash tests/test_api.sh

clean:
	rm -f $(TARGET)
