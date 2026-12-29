# pc-cups-backend, CUPS's "android" backend, built in the X11 bundle's Fedora container (../build_in_container.sh)
# and on a host to check it compiles. Shares pc-notifications' bridge client and JSON; no other library.
#   make [OUT=build]
CXX ?= c++
OUT ?= build
CXXFLAGS ?= -O2 -g -Wall -Wextra -Werror -std=c++20
override CXXFLAGS += -I../pc-notifications
SOURCES := main.cc ../pc-notifications/bridge.cc ../pc-notifications/json.cc
HEADERS := ../pc-notifications/bridge.h ../pc-notifications/json.h

$(OUT)/pc-cups-backend: $(SOURCES) $(HEADERS)
	@mkdir -p $(OUT)
	$(CXX) $(CXXFLAGS) -o $@ $(SOURCES)

clean:
	rm -rf $(OUT)

.PHONY: clean
