// Downloads the lists of POTA and SOTA and keeps them, converted, in the
// folder of the settings. Nothing but the request itself is sent.
#pragma once

#include <windows.h>

#include <memory>
#include <string>

#include "imdk/spots.h"

class SpotDownload {
public:
    enum class State { Idle, Running, Done, Failed };

    // `message` is posted to the window when something changed.
    // The result goes to `file`, which stays as it is when this fails.
    void start(HWND window, UINT message, imdk::SpotType type, const std::wstring& url, const std::wstring& file);
    State state() const;
    int percent() const;  // -1: not known

private:
    struct Job;
    static void run(std::shared_ptr<Job> job);

    std::shared_ptr<Job> job_;  // the thread has it too, so closing the app does not wait for the network
};
