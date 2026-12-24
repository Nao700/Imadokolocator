#include "receiver.h"

#include <algorithm>
#include <cstdio>
#include <utility>
#include <vector>

using imdk::NmeaParser;

void Receiver::start_serial(const std::wstring& port, int baud, int hint) {
    stop();
    thread_ = std::thread(&Receiver::run_serial, this, port, baud, hint);
}

void Receiver::start_replay(const std::wstring& path) {
    stop();
    thread_ = std::thread(&Receiver::run_replay, this, path);
}

void Receiver::stop() {
    if (thread_.joinable()) {
        SetEvent(stop_event_);
        thread_.join();
        ResetEvent(stop_event_);
    }
    parser_.reset();
    ubx_.reset();
    l1s_ = imdk::L1sDecoder();
    std::lock_guard<std::mutex> lock(mutex_);
    status_ = ReceiverStatus();
    reports_.clear();
}

ReceiverStatus Receiver::status() {
    posted_ = false;
    std::lock_guard<std::mutex> lock(mutex_);
    return status_;
}

std::vector<imdk::L1sReport> Receiver::take_reports() {
    std::vector<imdk::L1sReport> r;
    std::lock_guard<std::mutex> lock(mutex_);
    r.swap(reports_);
    return r;
}

void Receiver::notify() {
    if (!posted_.exchange(true)) PostMessageW(window_, message_, 0, 0);
}

bool Receiver::wait(DWORD ms) { return WaitForSingleObject(stop_event_, ms) == WAIT_TIMEOUT; }

void Receiver::set_state(LinkState s, int baud, DWORD error) {
    {
        std::lock_guard<std::mutex> lock(mutex_);
        status_.state = s;
        status_.baud = baud;
        status_.error = error;
        if (s == LinkState::Receiving && !status_.first_baud) status_.first_baud = baud;
        if (s == LinkState::Lost) status_.l1s_ready = false;
    }
    notify();
}

NmeaParser::Event Receiver::feed(char c) {
    const NmeaParser::Event e = parser_.feed(c);
    if (e == NmeaParser::Event::Fix) {
        {
            std::lock_guard<std::mutex> lock(mutex_);
            status_.fix = parser_.fix();
            if (status_.fix.valid) status_.fix_tick = GetTickCount64();
        }
        notify();
    }
    if (e == NmeaParser::Event::L1s) on_l1s(parser_.l1s());

    if (ubx_.feed(static_cast<uint8_t>(c))) {
        imdk::L1sFrame frame;
        if (ubx_.type() == imdk::kUbxRxmSfrbx) {
            if (imdk::l1s_from_sfrbx(ubx_.payload(), ubx_.size(), frame)) on_l1s(frame);
        } else {
            reply_ += setup_.handle(ubx_);
        }
    }
    return e;
}

void Receiver::on_l1s(const imdk::L1sFrame& frame) {
    if (!frame.crc_ok()) return;
    // The year comes from the receiver, or from this computer until it knows.
    const imdk::Fix& f = parser_.fix();
    imdk::UtcTime now = {f.year, f.month, f.day, f.hour, f.minute};
    if (!f.has_date) {
        SYSTEMTIME st;
        GetSystemTime(&st);
        now = {st.wYear, st.wMonth, st.wDay, st.wHour, st.wMinute};
    }
    imdk::L1sReport report;
    const bool ok = l1s_.decode(frame, now, report);
    {
        std::lock_guard<std::mutex> lock(mutex_);
        status_.l1s_tick = GetTickCount64();
        if (ok) reports_.push_back(std::move(report));
    }
    if (ok) notify();
}

static bool set_baud(HANDLE h, int baud) {
    DCB dcb = {};
    dcb.DCBlength = sizeof dcb;
    if (!GetCommState(h, &dcb)) return false;
    dcb.BaudRate = static_cast<DWORD>(baud);
    dcb.fBinary = TRUE;
    dcb.fParity = FALSE;
    dcb.ByteSize = 8;
    dcb.Parity = NOPARITY;
    dcb.StopBits = ONESTOPBIT;
    dcb.fOutxCtsFlow = dcb.fOutxDsrFlow = FALSE;
    dcb.fDsrSensitivity = FALSE;
    dcb.fOutX = dcb.fInX = FALSE;
    dcb.fNull = dcb.fErrorChar = dcb.fAbortOnError = FALSE;
    // USB CDC receivers send only while DTR is on.
    dcb.fDtrControl = DTR_CONTROL_ENABLE;
    dcb.fRtsControl = RTS_CONTROL_ENABLE;
    return SetCommState(h, &dcb) != 0;
}

static void write_port(HANDLE h, const std::string& bytes) {
    DWORD n;
    if (!bytes.empty() && WriteFile(h, bytes.data(), static_cast<DWORD>(bytes.size()), &n, nullptr)) FlushFileBuffers(h);
}

// Returns false on a port error (GetLastError is set), true when stopping.
bool Receiver::read_port(HANDLE h, int fixed_baud, int hint) {
    std::vector<int> rates;
    if (fixed_baud) {
        rates.push_back(fixed_baud);
    } else {
        if (hint) rates.push_back(hint);
        for (int b : {9600, 115200, 38400, 4800, 57600, 19200, 230400, 460800})
            if (b != hint) rates.push_back(b);
    }
    // Return as soon as anything arrives, or after 200 ms.
    COMMTIMEOUTS t = {MAXDWORD, MAXDWORD, 200, 0, 1000};
    if (!SetCommTimeouts(h, &t)) return false;

    constexpr ULONGLONG kTryMs = 2500;     // receivers send at least once a second
    constexpr ULONGLONG kSilentMs = 5000;
    size_t rate = 0;
    bool locked = false;
    bool any_rate_ok = false;
    LinkState shown = LinkState::Detecting;
    // u-blox receivers are asked for L1S once their speed is known.
    int asked = 0;
    ULONGLONG ask_at = 0;
    bool switched = false;
    setup_ = imdk::UbxL1sSetup();
    reply_.clear();
    for (;;) {
        const int baud = rates[rate];
        if (!locked && rates.size() > 1) set_state(LinkState::Detecting, baud);
        // A driver may refuse the fast rates; skip those.
        const bool rate_ok = set_baud(h, baud);
        const DWORD err = GetLastError();
        any_rate_ok |= rate_ok;
        if (!rate_ok && rate + 1 == rates.size() && !any_rate_ok) {
            SetLastError(err);
            return false;
        }
        if (rate_ok) {
            PurgeComm(h, PURGE_RXCLEAR);
            ULONGLONG last = GetTickCount64();
            for (;;) {
                if (!wait(0)) {
                    write_port(h, setup_.restore());
                    return true;
                }
                char buf[256];
                DWORD n = 0;
                if (!ReadFile(h, buf, sizeof buf, &n, nullptr)) return false;
                for (DWORD i = 0; i < n; ++i) {
                    if (feed(buf[i]) == NmeaParser::Event::None) continue;
                    last = GetTickCount64();
                    if (!locked || shown != LinkState::Receiving) set_state(shown = LinkState::Receiving, baud);
                    locked = true;
                }
                if (locked && asked < 3 && !setup_.answered() && GetTickCount64() >= ask_at) {
                    if (!asked++) setup_.begin(baud, !fixed_baud);
                    ask_at = GetTickCount64() + 2000;
                    write_port(h, setup_.questions());
                }
                if (setup_.enabled()) {
                    std::lock_guard<std::mutex> lock(mutex_);
                    status_.l1s_ready = true;
                }
                if (!reply_.empty()) {
                    write_port(h, reply_);
                    reply_.clear();
                    if (const int faster = setup_.take_new_baud()) {
                        const auto it = std::find(rates.begin(), rates.end(), faster);
                        if (it != rates.end()) {
                            rate = static_cast<size_t>(it - rates.begin());
                            switched = true;
                            break;
                        }
                    }
                }
                const ULONGLONG quiet = GetTickCount64() - last;
                if (!locked && rates.size() > 1 && quiet > kTryMs) break;
                if (quiet > kSilentMs) {
                    // An unplugged USB port may keep "reading" nothing without an error.
                    DWORD errors;
                    COMSTAT stat;
                    if (!ClearCommError(h, &errors, &stat)) return false;
                    if (shown != LinkState::Silent) set_state(shown = LinkState::Silent, baud);
                }
            }
        }
        if (switched) {
            // Should the receiver stay at the old speed, the search finds it again.
            if (!wait(100)) {
                write_port(h, setup_.restore());
                return true;
            }
            switched = locked = false;
            continue;
        }
        rate = (rate + 1) % rates.size();
    }
}

void Receiver::run_serial(std::wstring port, int baud, int hint) {
    set_state(LinkState::Opening);
    do {
        HANDLE h = CreateFileW((L"\\\\.\\" + port).c_str(), GENERIC_READ | GENERIC_WRITE, 0, nullptr, OPEN_EXISTING, 0,
                               nullptr);
        DWORD error;
        if (h != INVALID_HANDLE_VALUE) {
            const bool stopping = read_port(h, baud, hint);
            error = GetLastError();
            CloseHandle(h);
            if (stopping) return;
            parser_.reset();
            ubx_.reset();
        } else {
            error = GetLastError();
        }
        set_state(LinkState::Lost, 0, error);
    } while (wait(2000));  // comes back by itself when the receiver is plugged in again
}

void Receiver::run_replay(std::wstring path) {
    std::FILE* f = _wfopen(path.c_str(), L"rb");
    if (!f) {
        set_state(LinkState::Lost, 0, ERROR_FILE_NOT_FOUND);
        return;
    }
    set_state(LinkState::Receiving);
    // One second of real time per second of recorded time.
    int last_second = -1;
    std::string line;  // or a piece of a binary message
    bool stopping = false;
    for (int c = 0; !stopping && c != EOF;) {
        line.clear();
        while (line.size() < 4096 && (c = std::fgetc(f)) != EOF) {
            line += static_cast<char>(c);
            if (c == '\n') break;
        }
        // Look ahead at the time, so the pause comes before the new position.
        NmeaParser peek;
        for (char ch : line) peek.feed(ch);
        if (peek.fix().has_time && peek.fix().second != last_second) {
            if (last_second >= 0) stopping = !wait(1000);
            last_second = peek.fix().second;
        }
        for (char ch : line)
            if (!stopping) feed(ch);
    }
    std::fclose(f);
    if (!stopping) set_state(LinkState::Finished);
}
