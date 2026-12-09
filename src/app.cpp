// SPDX-License-Identifier: AGPL-3.0-or-later
// PhotoCreator: the News Post Studio interface in a WebView2 window, with masking in native C++.
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <shellapi.h>
#include <shlobj.h>
#include <shlwapi.h>

#include <WebView2.h>

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <deque>
#include <filesystem>
#include <fstream>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <stdexcept>
#include <string>
#include <thread>
#include <utility>
#include <vector>

#include "engine.hpp"
#include "fetch_win.hpp"
#include "models.hpp"

namespace fs = std::filesystem;

namespace {
// A reserved .example name: it never exists on the network, every request is answered here.
const std::wstring kOrigin = L"https://photocreator.example/";
constexpr UINT WM_JOB_DONE = WM_APP + 1;
constexpr UINT_PTR kSmokeTimer = 1;
constexpr int kMaxSide = 1600;  // matches the interface's inference input limit

// ---------------------------------------------------------------- COM helpers
template <class T>
class Ref {
public:
    Ref() = default;
    Ref(const Ref& other) : p_(other.p_) {
        if (p_) p_->AddRef();
    }
    Ref(Ref&& other) noexcept : p_(other.p_) { other.p_ = nullptr; }
    Ref& operator=(Ref other) noexcept {
        std::swap(p_, other.p_);
        return *this;
    }
    ~Ref() { reset(); }
    static Ref retain(T* p) {
        Ref ref;
        ref.p_ = p;
        if (p) p->AddRef();
        return ref;
    }
    T** put() {
        reset();
        return &p_;
    }
    T* get() const { return p_; }
    T* operator->() const { return p_; }
    explicit operator bool() const { return p_ != nullptr; }
    void reset() {
        if (p_) p_->Release();
        p_ = nullptr;
    }

private:
    T* p_ = nullptr;
};

template <class Interface, class... Args>
class Callback final : public Interface {
public:
    explicit Callback(std::function<HRESULT(Args...)> call) : call_(std::move(call)) {}
    HRESULT STDMETHODCALLTYPE Invoke(Args... args) override { return call_(args...); }
    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID id, void** out) override {
        if (id == IID_IUnknown || id == __uuidof(Interface)) {
            *out = static_cast<Interface*>(this);
            AddRef();
            return S_OK;
        }
        *out = nullptr;
        return E_NOINTERFACE;
    }
    ULONG STDMETHODCALLTYPE AddRef() override { return ++refs_; }
    ULONG STDMETHODCALLTYPE Release() override {
        const ULONG left = --refs_;
        if (!left) delete this;
        return left;
    }

private:
    std::atomic<ULONG> refs_{1};
    std::function<HRESULT(Args...)> call_;
};

template <class T>
struct Identity {
    using type = T;
};
// Argument types are spelled out at the call site, so a lambda can be passed directly.
template <class Interface, class... Args>
Ref<Interface> callback(typename Identity<std::function<HRESULT(Args...)>>::type call) {
    Ref<Interface> ref;
    *ref.put() = new Callback<Interface, Args...>(std::move(call));
    return ref;
}

std::wstring take(LPWSTR text) {
    std::wstring out = text ? text : L"";
    CoTaskMemFree(text);
    return out;
}

// ---------------------------------------------------------------- masking worker
struct Job {
    long long id = 0;
    int width = 0, height = 0;
    bool detail = false, gpu = false;
    std::vector<std::uint8_t> rgba, alpha;
    std::string error, device, note;  // device: "cpu" or "gpu"; note: why the graphics card was not used
    std::atomic<bool> cancelled{false};
    std::atomic<int> stage{0};  // 0 waiting, 1 download, 2 compute
    std::atomic<int> percent{-1};
    Ort::RunOptions options;

    void cancel() {
        cancelled = true;
        options.SetTerminate();
    }
};

class Worker {
public:
    void start(fs::path models, std::function<void(std::shared_ptr<Job>)> done) {
        models_ = std::move(models);
        done_ = std::move(done);
        thread_ = std::thread([this] { loop(); });
    }
    void add(std::shared_ptr<Job> job) {
        {
            std::lock_guard<std::mutex> lock(mutex_);
            queue_.push_back(std::move(job));
        }
        wake_.notify_one();
    }
    void stop() {
        {
            std::lock_guard<std::mutex> lock(mutex_);
            stopping_ = true;
            for (auto& job : queue_) job->cancel();
            if (current_) current_->cancel();
        }
        wake_.notify_one();
        if (thread_.joinable()) thread_.join();
    }

private:
    void loop() {
        std::unique_ptr<pc::Engine> engine;
        for (;;) {
            std::shared_ptr<Job> job;
            {
                std::unique_lock<std::mutex> lock(mutex_);
                current_.reset();
                if (!wake_.wait_for(lock, std::chrono::minutes(3), [this] { return stopping_ || !queue_.empty(); })) {
                    if (engine) engine->unload();  // give the memory back when idle
                    continue;
                }
                if (stopping_) return;
                job = current_ = queue_.front();
                queue_.pop_front();
            }
            try {
                if (!engine) engine = std::make_unique<pc::Engine>();
                run(*engine, *job);
            } catch (const std::exception& error) {
                job->error = error.what();
            }
            job->rgba = {};
            done_(job);
        }
    }
    void run(pc::Engine& engine, Job& job) {
        if (job.cancelled) throw std::runtime_error("cancelled");
        job.stage = 1;
        const auto fetch = [&job](const std::string& url, std::vector<std::uint8_t>& out, std::string& error) {
            return pc::https_get(url, out, error, job.cancelled);
        };
        const fs::path model = pc::ensure_model(
            pc::model_info(job.detail), models_, fetch, [&job](int percent) { job.percent = percent; }, job.cancelled);
        job.percent = -1;
        job.stage = 2;
        try {
            job.alpha = engine.mask(model, job.gpu, job.rgba.data(), job.width, job.height, job.options, job.cancelled,
                                    job.device, job.note);
        } catch (const Ort::Exception&) {
            if (!engine.loaded() && !job.cancelled) {
                std::error_code ignored;
                fs::remove(model, ignored);  // damaged on disk: download again next time
            }
            throw;
        }
    }

    fs::path models_;
    std::function<void(std::shared_ptr<Job>)> done_;
    std::mutex mutex_;
    std::condition_variable wake_;
    std::deque<std::shared_ptr<Job>> queue_;
    std::shared_ptr<Job> current_;
    bool stopping_ = false;
    std::thread thread_;
};

// ---------------------------------------------------------------- application
struct Pending {
    std::shared_ptr<Job> job;
    Ref<ICoreWebView2WebResourceRequestedEventArgs> args;
    Ref<ICoreWebView2Deferral> deferral;
};

struct App {
    HWND window = nullptr;
    fs::path ui, data;
    std::wstring smoke_result;  // non-empty in --smoke-test mode
    bool smoke_started = false;
    int exit_code = 0;
    Ref<ICoreWebView2Environment> environment;
    Ref<ICoreWebView2Controller> controller;
    Ref<ICoreWebView2> view;
    std::map<long long, Pending> pending;  // UI thread only
    std::mutex finished_mutex;
    std::vector<std::shared_ptr<Job>> finished;
    Worker worker;

    void finish_smoke(const std::wstring& message) {
        std::string line;
        for (const wchar_t c : message) line += c < 128 ? static_cast<char>(c) : '?';
        std::ofstream(fs::path(smoke_result), std::ios::trunc) << line << '\n';
        exit_code = message == L"OK" ? 0 : 1;
        DestroyWindow(window);
    }
    void startup_failed(const wchar_t* message) {
        if (!smoke_result.empty()) {
            finish_smoke(std::wstring(L"FAIL ") + message);
            return;
        }
        MessageBoxW(window, message, L"PhotoCreator", MB_ICONERROR);
        DestroyWindow(window);
    }
} app;

Ref<ICoreWebView2WebResourceResponse> response(int status, const std::wstring& type, const void* data, std::size_t size,
                                               const std::wstring& extra_headers = L"") {
    Ref<IStream> stream;
    *stream.put() = SHCreateMemStream(static_cast<const BYTE*>(data), static_cast<UINT>(size));
    std::wstring headers = L"Content-Type: " + type + L"\r\nCache-Control: no-store\r\n" + extra_headers;
    if (type.rfind(L"text/html", 0) == 0)
        headers += L"Content-Security-Policy: default-src 'self'; img-src 'self' blob: data:; "
                   L"style-src 'self' 'unsafe-inline'; object-src 'none'\r\n";
    Ref<ICoreWebView2WebResourceResponse> out;
    app.environment->CreateWebResourceResponse(stream.get(), status, status == 200 ? L"OK" : L"Error", headers.c_str(),
                                               out.put());
    return out;
}
Ref<ICoreWebView2WebResourceResponse> text_response(int status, const std::string& text,
                                                    const wchar_t* type = L"text/plain; charset=utf-8") {
    return response(status, type, text.data(), text.size());
}

long long query_number(const std::wstring& query, const std::wstring& name) {
    const std::wstring key = L"&" + name + L"=";
    const std::wstring all = L"&" + query;
    const auto at = all.find(key);
    return at == std::wstring::npos ? 0 : _wtoi64(all.c_str() + at + key.size());
}

bool read_stream(IStream* stream, std::vector<std::uint8_t>& out, std::size_t expected) {
    out.resize(expected);
    std::size_t done = 0;
    while (stream && done < expected) {
        ULONG read = 0;
        if (FAILED(stream->Read(out.data() + done, static_cast<ULONG>(expected - done), &read)) || !read) break;
        done += read;
    }
    BYTE extra = 0;
    ULONG more = 0;
    if (stream) stream->Read(&extra, 1, &more);
    return done == expected && !more;
}

Ref<ICoreWebView2WebResourceResponse> static_file(const std::wstring& path) {
    const std::wstring name = path.empty() ? L"index.html" : path;
    if (name.find(L"..") != std::wstring::npos || name.find_first_of(L"\\:%") != std::wstring::npos || name[0] == L'/')
        return text_response(404, "Not found");
    std::ifstream in(app.ui / name, std::ios::binary);
    if (!in) return text_response(404, "Not found");
    const std::string body((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    const std::wstring extension = fs::path(name).extension().wstring();
    const wchar_t* type = extension == L".html"   ? L"text/html; charset=utf-8"
                          : extension == L".js"   ? L"text/javascript; charset=utf-8"
                          : extension == L".css"  ? L"text/css; charset=utf-8"
                          : extension == L".json" ? L"application/json"
                                                  : L"text/plain; charset=utf-8";
    return response(200, type, body.data(), body.size());
}

HRESULT on_request(ICoreWebView2WebResourceRequestedEventArgs* args) {
    Ref<ICoreWebView2WebResourceRequest> request;
    args->get_Request(request.put());
    LPWSTR raw_uri = nullptr, raw_method = nullptr;
    request->get_Uri(&raw_uri);
    request->get_Method(&raw_method);
    const std::wstring uri = take(raw_uri), method = take(raw_method);
    if (uri.rfind(kOrigin, 0) != 0) return S_OK;

    std::wstring path = uri.substr(kOrigin.size()), query;
    if (const auto hash = path.find(L'#'); hash != std::wstring::npos) path.resize(hash);
    if (const auto mark = path.find(L'?'); mark != std::wstring::npos) {
        query = path.substr(mark + 1);
        path.resize(mark);
    }
    const auto reply = [args](const Ref<ICoreWebView2WebResourceResponse>& value) {
        args->put_Response(value.get());
        return S_OK;
    };
    const long long id = query_number(query, L"job");

    if (path == L"api/progress") {
        const auto found = app.pending.find(id);
        const int stage = found == app.pending.end() ? 0 : found->second.job->stage.load();
        const int percent = found == app.pending.end() ? -1 : found->second.job->percent.load();
        const char* names[] = {"waiting", "download", "compute"};
        return reply(text_response(
            200, std::string("{\"stage\":\"") + names[stage] + "\",\"percent\":" + std::to_string(percent) + "}",
            L"application/json"));
    }
    if (path == L"api/cancel" && method == L"POST") {
        const auto found = app.pending.find(id);
        if (found != app.pending.end()) found->second.job->cancel();
        return reply(text_response(200, "ok"));
    }
    if (path == L"api/segment" && method == L"POST") {
        const long long width = query_number(query, L"w"), height = query_number(query, L"h");
        if (id <= 0 || app.pending.count(id) || width < 1 || height < 1 || width > kMaxSide || height > kMaxSide)
            return reply(text_response(400, "Invalid masking request."));
        try {
            auto job = std::make_shared<Job>();
            job->id = id;
            job->width = int(width);
            job->height = int(height);
            job->detail = query.find(L"quality=detail") != std::wstring::npos;
            job->gpu = query.find(L"device=gpu") != std::wstring::npos;
            Ref<IStream> content;
            request->get_Content(content.put());
            if (!read_stream(content.get(), job->rgba, std::size_t(width * height * 4)))
                return reply(text_response(400, "Incomplete photograph data."));
            Pending entry{job, Ref<ICoreWebView2WebResourceRequestedEventArgs>::retain(args), {}};
            args->GetDeferral(entry.deferral.put());
            app.pending.emplace(id, std::move(entry));
            app.worker.add(std::move(job));
            return S_OK;
        } catch (const std::exception& error) {
            return reply(text_response(500, error.what()));
        }
    }
    return reply(static_file(path));
}

void complete_jobs() {
    std::vector<std::shared_ptr<Job>> done;
    {
        std::lock_guard<std::mutex> lock(app.finished_mutex);
        done.swap(app.finished);
    }
    for (const auto& job : done) {
        const auto found = app.pending.find(job->id);
        if (found == app.pending.end()) continue;
        // Which processor made the mask, and why the graphics card was skipped (plain ASCII, one line).
        std::wstring note;
        for (const char c : job->note.substr(0, 160)) note += (c >= 32 && c < 127) ? wchar_t(c) : L' ';
        const std::wstring info = std::wstring(L"X-Device: ") + (job->device == "gpu" ? L"gpu" : L"cpu") +
                                  L"\r\nX-Device-Note: " + note + L"\r\n";
        const auto value = job->error.empty() && !job->cancelled
                               ? response(200, L"application/octet-stream", job->alpha.data(), job->alpha.size(), info)
                               : text_response(500, job->error.empty() ? "cancelled" : job->error);
        found->second.args->put_Response(value.get());
        found->second.deferral->Complete();
        app.pending.erase(found);
    }
}

const wchar_t* const kSmokeScript = LR"JS((async()=>{try{
  for(let i=0;i<150&&!document.getElementById('background-tag')?.value;i++)await new Promise(r=>setTimeout(r,100));
  if(!document.getElementById('background-tag')?.value)throw Error('the interface did not start');
  const {Segmenter}=await import('/js/segmentation.js');
  const width=64,height=80,rgba=new Uint8Array(width*height*4).fill(200);
  for(const quality of ['compact','detail']){
    const alpha=await new Segmenter().run({rgba,width,height},quality,()=>{});
    if(alpha.length!==width*height)throw Error('wrong mask size');
  }
  chrome.webview.postMessage('OK');
}catch(error){chrome.webview.postMessage('FAIL '+error.message);}})())JS";

void resize_view() {
    if (!app.controller) return;
    RECT bounds;
    GetClientRect(app.window, &bounds);
    app.controller->put_Bounds(bounds);
}

void configure_view(ICoreWebView2Controller* controller) {
    app.controller = Ref<ICoreWebView2Controller>::retain(controller);
    controller->get_CoreWebView2(app.view.put());
    resize_view();

    Ref<ICoreWebView2Settings> settings;
    app.view->get_Settings(settings.put());
    settings->put_IsStatusBarEnabled(FALSE);
    settings->put_AreDevToolsEnabled(FALSE);

    EventRegistrationToken token;
    app.view->AddWebResourceRequestedFilter((kOrigin + L"*").c_str(), COREWEBVIEW2_WEB_RESOURCE_CONTEXT_ALL);
    app.view->add_WebResourceRequested(
        callback<ICoreWebView2WebResourceRequestedEventHandler, ICoreWebView2*,
                 ICoreWebView2WebResourceRequestedEventArgs*>(
            [](ICoreWebView2*, ICoreWebView2WebResourceRequestedEventArgs* args) { return on_request(args); })
            .get(),
        &token);

    // The window only ever shows our own pages. Web links open in the normal browser.
    app.view->add_NavigationStarting(
        callback<ICoreWebView2NavigationStartingEventHandler, ICoreWebView2*,
                 ICoreWebView2NavigationStartingEventArgs*>(
            [](ICoreWebView2*, ICoreWebView2NavigationStartingEventArgs* args) {
                LPWSTR raw = nullptr;
                args->get_Uri(&raw);
                const std::wstring uri = take(raw);
                if (uri.rfind(kOrigin + L"licenses/", 0) == 0) {
                    const std::wstring name = uri.substr(kOrigin.size() + 9);
                    if (name.find_first_of(L"/\\:%?\"") == std::wstring::npos) {
                        const std::wstring file = L"\"" + (app.ui / L"licenses" / name).wstring() + L"\"";
                        ShellExecuteW(app.window, L"open", L"notepad.exe", file.c_str(), nullptr, SW_SHOWNORMAL);
                    }
                    args->put_Cancel(TRUE);
                } else if (uri.rfind(kOrigin, 0) != 0 && uri.rfind(L"blob:", 0) != 0) {
                    if (uri.rfind(L"https://", 0) == 0)
                        ShellExecuteW(app.window, L"open", uri.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
                    args->put_Cancel(TRUE);
                }
                return S_OK;
            })
            .get(),
        &token);
    app.view->add_NewWindowRequested(
        callback<ICoreWebView2NewWindowRequestedEventHandler, ICoreWebView2*,
                 ICoreWebView2NewWindowRequestedEventArgs*>(
            [](ICoreWebView2*, ICoreWebView2NewWindowRequestedEventArgs* args) {
                LPWSTR raw = nullptr;
                args->get_Uri(&raw);
                const std::wstring uri = take(raw);
                if (uri.rfind(L"https://", 0) == 0 && uri.rfind(kOrigin, 0) != 0)
                    ShellExecuteW(app.window, L"open", uri.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
                args->put_Handled(TRUE);
                return S_OK;
            })
            .get(),
        &token);

    if (!app.smoke_result.empty()) {
        app.view->add_WebMessageReceived(
            callback<ICoreWebView2WebMessageReceivedEventHandler, ICoreWebView2*,
                     ICoreWebView2WebMessageReceivedEventArgs*>(
                [](ICoreWebView2*, ICoreWebView2WebMessageReceivedEventArgs* args) {
                    LPWSTR raw = nullptr;
                    args->TryGetWebMessageAsString(&raw);
                    app.finish_smoke(take(raw));
                    return S_OK;
                })
                .get(),
            &token);
        app.view->add_NavigationCompleted(
            callback<ICoreWebView2NavigationCompletedEventHandler, ICoreWebView2*,
                     ICoreWebView2NavigationCompletedEventArgs*>(
                [](ICoreWebView2* view, ICoreWebView2NavigationCompletedEventArgs*) {
                    if (!app.smoke_started) view->ExecuteScript(kSmokeScript, nullptr);
                    app.smoke_started = true;
                    return S_OK;
                })
                .get(),
            &token);
    }
    app.view->Navigate(kOrigin.c_str());
}

void create_view() {
    const auto on_environment = callback<ICoreWebView2CreateCoreWebView2EnvironmentCompletedHandler, HRESULT,
                                         ICoreWebView2Environment*>(
        [](HRESULT result, ICoreWebView2Environment* environment) {
            if (FAILED(result) || !environment) {
                app.startup_failed(L"Microsoft Edge WebView2 could not start.");
                return S_OK;
            }
            app.environment = Ref<ICoreWebView2Environment>::retain(environment);
            environment->CreateCoreWebView2Controller(
                app.window,
                callback<ICoreWebView2CreateCoreWebView2ControllerCompletedHandler, HRESULT, ICoreWebView2Controller*>(
                    [](HRESULT created, ICoreWebView2Controller* controller) {
                        if (FAILED(created) || !controller)
                            app.startup_failed(L"The editor window could not be created.");
                        else
                            configure_view(controller);
                        return S_OK;
                    })
                    .get());
            return S_OK;
        });
    const std::wstring profile = (app.data / L"WebView2").wstring();
    if (FAILED(CreateCoreWebView2EnvironmentWithOptions(nullptr, profile.c_str(), nullptr, on_environment.get())))
        app.startup_failed(
            L"Microsoft Edge WebView2 Runtime is missing.\n\nInstall it free from "
            L"https://developer.microsoft.com/microsoft-edge/webview2/ and start PhotoCreator again.");
}

LRESULT CALLBACK window_proc(HWND window, UINT message, WPARAM wparam, LPARAM lparam) {
    switch (message) {
        case WM_SIZE:
            if (app.controller) app.controller->put_IsVisible(wparam != SIZE_MINIMIZED);
            resize_view();
            return 0;
        case WM_DPICHANGED: {
            const RECT* area = reinterpret_cast<const RECT*>(lparam);
            SetWindowPos(window, nullptr, area->left, area->top, area->right - area->left, area->bottom - area->top,
                         SWP_NOZORDER | SWP_NOACTIVATE);
            return 0;
        }
        case WM_SETFOCUS:
            if (app.controller) app.controller->MoveFocus(COREWEBVIEW2_MOVE_FOCUS_REASON_PROGRAMMATIC);
            return 0;
        case WM_JOB_DONE:
            complete_jobs();
            return 0;
        case WM_TIMER:
            if (wparam == kSmokeTimer) app.finish_smoke(L"FAIL timed out");
            return 0;
        case WM_DESTROY:
            PostQuitMessage(0);
            return 0;
        default:
            return DefWindowProcW(window, message, wparam, lparam);
    }
}
}  // namespace

int WINAPI wWinMain(HINSTANCE instance, HINSTANCE, PWSTR, int) {
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    if (FAILED(CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED))) return 1;

    int count = 0;
    if (LPWSTR* args = CommandLineToArgvW(GetCommandLineW(), &count)) {
        if (count == 3 && std::wstring(args[1]) == L"--smoke-test") app.smoke_result = args[2];
        LocalFree(args);
    }
    std::wstring module(32768, L'\0');
    module.resize(GetModuleFileNameW(nullptr, module.data(), static_cast<DWORD>(module.size())));
    app.ui = fs::path(module).parent_path() / L"ui";

    PWSTR local = nullptr;
    if (FAILED(SHGetKnownFolderPath(FOLDERID_LocalAppData, 0, nullptr, &local))) return 1;
    app.data = fs::path(take(local)) / L"PhotoCreator";

    WNDCLASSW type{};
    type.lpfnWndProc = window_proc;
    type.hInstance = instance;
    type.hCursor = LoadCursor(nullptr, IDC_ARROW);
    type.hbrBackground = CreateSolidBrush(RGB(16, 19, 24));
    type.lpszClassName = L"PhotoCreatorWindow";
    RegisterClassW(&type);
    app.window = CreateWindowExW(0, type.lpszClassName, L"PhotoCreator — News Post Studio", WS_OVERLAPPEDWINDOW,
                                 CW_USEDEFAULT, CW_USEDEFAULT, 1366, 900, nullptr, nullptr, instance, nullptr);
    if (!app.window) return 1;
    ShowWindow(app.window, app.smoke_result.empty() ? SW_SHOWMAXIMIZED : SW_SHOWNORMAL);
    if (!app.smoke_result.empty()) SetTimer(app.window, kSmokeTimer, 6 * 60 * 1000, nullptr);

    app.worker.start(app.data / L"models", [](std::shared_ptr<Job> job) {
        {
            std::lock_guard<std::mutex> lock(app.finished_mutex);
            app.finished.push_back(std::move(job));
        }
        PostMessageW(app.window, WM_JOB_DONE, 0, 0);
    });
    create_view();

    MSG message;
    while (GetMessageW(&message, nullptr, 0, 0) > 0) {
        TranslateMessage(&message);
        DispatchMessageW(&message);
    }

    app.worker.stop();
    app.pending.clear();
    if (app.controller) app.controller->Close();
    app.view.reset();
    app.controller.reset();
    app.environment.reset();
    CoUninitialize();
    return app.exit_code;
}
