#include "spot_download.h"

#include <winhttp.h>

#include <atomic>
#include <cstdio>
#include <thread>

#include "imdk/spot_files.h"

namespace {

constexpr size_t kMaxBytes = 100u << 20;  // the lists have 11 and 25 MB

struct Handle {
    HINTERNET h;
    explicit Handle(HINTERNET handle) : h(handle) {}
    ~Handle() {
        if (h) WinHttpCloseHandle(h);
    }
    Handle(const Handle&) = delete;
    Handle& operator=(const Handle&) = delete;
};

// Everything has to arrive: half a list would look like a whole one.
template <class F>
bool fetch(const std::wstring& url, std::string& body, F progress) {
    URL_COMPONENTS u = {};
    u.dwStructSize = sizeof u;
    u.dwHostNameLength = u.dwUrlPathLength = u.dwExtraInfoLength = static_cast<DWORD>(-1);
    if (!WinHttpCrackUrl(url.c_str(), 0, 0, &u)) return false;
    const std::wstring host(u.lpszHostName, u.dwHostNameLength);
    const std::wstring path(u.lpszUrlPath, u.dwUrlPathLength + u.dwExtraInfoLength);

    const Handle session(WinHttpOpen(L"imadoko-locator/" TEXT(APP_VERSION), WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY,
                                     WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0));
    if (!session.h) return false;
    WinHttpSetTimeouts(session.h, 15000, 15000, 15000, 30000);
    DWORD unpack = WINHTTP_DECOMPRESSION_FLAG_ALL;
    WinHttpSetOption(session.h, WINHTTP_OPTION_DECOMPRESSION, &unpack, sizeof unpack);
    const Handle connection(WinHttpConnect(session.h, host.c_str(), u.nPort, 0));
    if (!connection.h) return false;
    const Handle request(WinHttpOpenRequest(connection.h, L"GET", path.c_str(), nullptr, WINHTTP_NO_REFERER,
                                            WINHTTP_DEFAULT_ACCEPT_TYPES,
                                            u.nScheme == INTERNET_SCHEME_HTTPS ? WINHTTP_FLAG_SECURE : 0));
    if (!request.h || !WinHttpSendRequest(request.h, WINHTTP_NO_ADDITIONAL_HEADERS, 0, nullptr, 0, 0, 0) ||
        !WinHttpReceiveResponse(request.h, nullptr))
        return false;
    DWORD status = 0, size = sizeof status;
    if (!WinHttpQueryHeaders(request.h, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER, nullptr, &status, &size,
                             nullptr) ||
        status != 200)
        return false;
    // There is no length when the list comes compressed.
    DWORD length = 0;
    size = sizeof length;
    if (!WinHttpQueryHeaders(request.h, WINHTTP_QUERY_CONTENT_LENGTH | WINHTTP_QUERY_FLAG_NUMBER, nullptr, &length, &size,
                             nullptr))
        length = 0;

    std::string part(64 * 1024, '\0');
    for (;;) {
        DWORD n = 0;
        if (!WinHttpReadData(request.h, &part[0], static_cast<DWORD>(part.size()), &n)) return false;
        if (!n) break;
        if (body.size() + n > kMaxBytes) return false;
        body.append(part, 0, n);
        if (length) progress(static_cast<int>(100ull * body.size() / length));
    }
    return !length || body.size() == length;
}

bool save(const std::wstring& file, const std::string& bytes) {
    const std::wstring part = file + L".part";
    std::FILE* f = _wfopen(part.c_str(), L"wb");
    if (!f) return false;
    bool ok = std::fwrite(bytes.data(), 1, bytes.size(), f) == bytes.size();
    ok = std::fclose(f) == 0 && ok;
    return ok && MoveFileExW(part.c_str(), file.c_str(), MOVEFILE_REPLACE_EXISTING);
}

int today() {
    SYSTEMTIME t;
    GetLocalTime(&t);
    return t.wYear * 10000 + t.wMonth * 100 + t.wDay;
}

}  // namespace

struct SpotDownload::Job {
    HWND window;
    UINT message;
    imdk::SpotType type;
    std::wstring url, file;
    std::atomic<State> state{State::Running};
    std::atomic<int> percent{-1};
};

void SpotDownload::start(HWND window, UINT message, imdk::SpotType type, const std::wstring& url, const std::wstring& file) {
    if (state() == State::Running) return;
    job_ = std::make_shared<Job>();
    job_->window = window;
    job_->message = message;
    job_->type = type;
    job_->url = url;
    job_->file = file;
    std::thread(run, job_).detach();
}

void SpotDownload::run(std::shared_ptr<Job> job) {
    std::string csv;
    bool ok = fetch(job->url, csv, [&](int percent) {
        if (job->percent.exchange(percent) != percent) PostMessageW(job->window, job->message, 0, 0);
    });
    if (ok) {
        const std::string spots = imdk::spots_from_csv(csv, job->type, today());
        ok = !spots.empty() && save(job->file, spots);
    }
    job->state = ok ? State::Done : State::Failed;
    PostMessageW(job->window, job->message, 0, 0);
}

SpotDownload::State SpotDownload::state() const { return job_ ? job_->state.load() : State::Idle; }
int SpotDownload::percent() const { return job_ ? job_->percent.load() : -1; }
