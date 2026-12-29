// A media player of the container's session (org.mpris.MediaPlayer2.* on the session bus) as pc-mpris keeps it.
#pragma once

#include <systemd/sd-bus.h>

#include <cstdint>
#include <string>

namespace pcmpris {

constexpr char kNamePrefix[] = "org.mpris.MediaPlayer2.";
constexpr char kObjectPath[] = "/org/mpris/MediaPlayer2";
constexpr char kRootInterface[] = "org.mpris.MediaPlayer2";
constexpr char kPlayerInterface[] = "org.mpris.MediaPlayer2.Player";

struct Player {
    std::string name;   // the bus name: the player's id toward Android
    std::string owner;  // its unique name, what signals come from
    std::string identity;
    std::string desktopEntry;
    std::string title;
    std::string artist;
    std::string album;
    std::string artUrl;
    std::string trackId;
    std::string status = "Stopped";
    int64_t lengthUs = 0;
    int64_t positionUs = 0;
    double rate = 1.0;
    bool canPlay = false;
    bool canPause = false;
    bool canNext = false;
    bool canPrevious = false;
    bool canSeek = false;
};

// An a{sv} of one of the player's interfaces (GetAll's reply, PropertiesChanged's changed ones): what the
// player knows is applied, the rest is skipped. Negative errno when the message is not one.
int readProperties(sd_bus_message* m, Player& player);

// The player's properties and its position, read now. Each call waits for the player at most the bus's method
// timeout. Negative errno when the player does not answer.
int refresh(sd_bus* bus, Player& player);
int refreshPosition(sd_bus* bus, Player& player);

}  // namespace pcmpris
