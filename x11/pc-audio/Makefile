# pc-audio, built in the X11 bundle's Fedora container (../build_in_container.sh, which installs it as pc-audio.bin
# behind a launcher) and on a host to check it compiles. Needs libpipewire-0.3; shares pc-notifications' bridge
# client and JSON.
#   make [OUT=build]
CXX ?= c++
OUT ?= build
CXXFLAGS ?= -O2 -g -Wall -Wextra -Werror -std=c++20
PKGS := libpipewire-0.3
# PipeWire's headers are C, warned about as system headers are not.
override CXXFLAGS += -I. -I../pc-notifications $(patsubst -I%,-isystem %,$(shell pkg-config --cflags $(PKGS)))
LIBS := $(shell pkg-config --libs $(PKGS))
SOURCES := $(wildcard *.cc) ../pc-notifications/bridge.cc ../pc-notifications/json.cc
HEADERS := $(wildcard *.h) ../pc-notifications/bridge.h ../pc-notifications/json.h

$(OUT)/pc-audio: $(SOURCES) $(HEADERS)
	@mkdir -p $(OUT)
	$(CXX) $(CXXFLAGS) -o $@ $(SOURCES) $(LIBS)

clean:
	rm -rf $(OUT)

.PHONY: clean
