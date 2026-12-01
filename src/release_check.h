#pragma once

namespace release_check {
enum class Status { Pending, Unavailable, Current, Available };
enum class Install { Idle, Running, Failed, Restarting };

struct Result {
    Status status = Status::Pending;
    char version[24] = {};
    char sha256[65] = {};
};

// Call from the Arduino loop after Wi-Fi connects. Network work is asynchronous.
void start();
Result result();
bool requestInstall(const char *version);
Install installStatus();
}
