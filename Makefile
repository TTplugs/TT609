CXX ?= g++

BUNDLE := TT609.lv2
TARGET := $(BUNDLE)/TT609.so
SRC := src/tt609.cpp

CXXFLAGS := -O3 -fPIC -std=c++17 -Wall -Wextra -fno-exceptions -fno-rtti -fvisibility=hidden -Iinclude
CXXFLAGS += $(shell pkg-config --cflags lv2 2>/dev/null)
LDFLAGS := -shared -Wl,--as-needed -lm

.PHONY: all clean check ttl

all: $(TARGET) ttl

$(BUNDLE):
	mkdir -p $(BUNDLE)

$(TARGET): $(SRC) | $(BUNDLE)
	$(CXX) $(CXXFLAGS) $(SRC) -o $(TARGET) $(LDFLAGS)

ttl: | $(BUNDLE)
	cp -f manifest.ttl $(BUNDLE)/
	cp -f TT609.ttl $(BUNDLE)/

check: all
	test -f $(TARGET)
	test -f $(BUNDLE)/manifest.ttl
	test -f $(BUNDLE)/TT609.ttl
	nm -D $(TARGET) | grep -q ' lv2_descriptor$$'

clean:
	rm -rf $(BUNDLE)
