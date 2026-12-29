# pc-camera, built in the X11 bundle's Fedora container (../build_in_container.sh, which installs it as pc-camera.bin
# behind a launcher, as pc-screencast) and on a host to check it compiles. Needs libpipewire-0.3; shares
# pc-notifications' bridge client and JSON, and pc-screencast's socket messages.
#   make [OUT=build]
CXX ?= c++
OUT ?= build
CXXFLAGS ?= -O2 -g -Wall -Wextra -Werror -std=c++20
PKGS := libpipewire-0.3
# PipeWire's headers are C, warned about as system headers are not.
override CXXFLAGS += -I. -I../pc-notifications -I../pc-screencast $(patsubst -I%,-isystem %,$(shell pkg-config --cflags $(PKGS)))
LIBS := $(shell pkg-config --libs $(PKGS))
SOURCES := $(wildcard *.cc) ../pc-notifications/bridge.cc ../pc-notifications/json.cc ../pc-screencast/cast_socket.cc
HEADERS := $(wildcard *.h) ../pc-notifications/bridge.h ../pc-notifications/json.h ../pc-screencast/cast_socket.h

$(OUT)/pc-camera: $(SOURCES) $(HEADERS)
	@mkdir -p $(OUT)
	$(CXX) $(CXXFLAGS) -o $@ $(SOURCES) $(LIBS)

clean:
	rm -rf $(OUT)

.PHONY: clean
