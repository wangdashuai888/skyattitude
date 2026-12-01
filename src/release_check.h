#pragma once

namespace release_check {
enum class Status { Pending, Unavailable, Current, Available };

struct Result {
    Status status = Status::Pending;
    char version[24] = {};
};

// Call from the Arduino loop after Wi-Fi connects. Network work is asynchronous.
void start();
Result result();
}
