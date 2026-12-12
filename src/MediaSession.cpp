#include "MediaSession.h"

#include <shcore.h>
#include <wincodec.h>
#include <winrt/Windows.Foundation.h>
#include <winrt/Windows.Foundation.Collections.h>
#include <winrt/Windows.Media.Control.h>
#include <winrt/Windows.Media.h>
#include <winrt/Windows.Storage.Streams.h>
#include <winrt/base.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cwctype>
#include <utility>
#include <mutex>
#include <thread>

using namespace winrt::Windows::Media::Control;

namespace {
constexpr UINT kArtPx = 128;  // album art is kept at 128x128 (64 KB) and drawn at about 56-60 DIPs

// Decode the thumbnail stream, crop it to a centred square and scale to kArtPx. Returns false on any failure.
bool DecodeArt(winrt::Windows::Storage::Streams::IRandomAccessStreamWithContentType const& stream,
               std::vector<uint8_t>& out) {
    winrt::com_ptr<IStream> is;
    if (FAILED(CreateStreamOverRandomAccessStream(winrt::get_unknown(stream), IID_PPV_ARGS(is.put())))) return false;
    winrt::com_ptr<IWICImagingFactory> f;
    if (FAILED(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(f.put())))) return false;
    winrt::com_ptr<IWICBitmapDecoder> dec;
    if (FAILED(f->CreateDecoderFromStream(is.get(), nullptr, WICDecodeMetadataCacheOnDemand, dec.put()))) return false;
    winrt::com_ptr<IWICBitmapFrameDecode> fr;
    if (FAILED(dec->GetFrame(0, fr.put()))) return false;
    UINT w = 0, h = 0;
    if (FAILED(fr->GetSize(&w, &h)) || w == 0 || h == 0) return false;
    const UINT side = std::min(w, h);
    WICRect rc{(INT)((w - side) / 2), (INT)((h - side) / 2), (INT)side, (INT)side};
    winrt::com_ptr<IWICBitmapClipper> clip;
    if (FAILED(f->CreateBitmapClipper(clip.put())) || FAILED(clip->Initialize(fr.get(), &rc))) return false;
    winrt::com_ptr<IWICBitmapScaler> sc;
    if (FAILED(f->CreateBitmapScaler(sc.put())) ||
        FAILED(sc->Initialize(clip.get(), kArtPx, kArtPx, WICBitmapInterpolationModeFant))) return false;
    winrt::com_ptr<IWICFormatConverter> cv;
    if (FAILED(f->CreateFormatConverter(cv.put())) ||
        FAILED(cv->Initialize(sc.get(), GUID_WICPixelFormat32bppPBGRA, WICBitmapDitherTypeNone, nullptr, 0.0,
                              WICBitmapPaletteTypeCustom))) return false;
    out.resize((size_t)kArtPx * kArtPx * 4);
    return SUCCEEDED(cv->CopyPixels(nullptr, kArtPx * 4, (UINT)out.size(), out.data()));
}

// A colour for glows: the average of the art weighted towards saturated, not-too-dark pixels, then lifted so it is
// always visible against black. px is premultiplied BGRA, kArtPx x kArtPx.
uint32_t AccentOf(const std::vector<uint8_t>& px) {
    double r = 0, g = 0, b = 0, wsum = 0, ar = 0, ag = 0, ab = 0;
    const size_t n = px.size() / 4;
    for (size_t i = 0; i < n; i += 3) {  // every third pixel is plenty
        const double pb = px[i * 4] / 255.0, pg = px[i * 4 + 1] / 255.0, pr = px[i * 4 + 2] / 255.0;
        const double mx = std::max({pr, pg, pb}), mn = std::min({pr, pg, pb});
        const double sat = mx > 0.0 ? (mx - mn) / mx : 0.0;
        const double w = sat * sat * mx * mx + 0.002;
        r += pr * w; g += pg * w; b += pb * w; wsum += w;
        ar += pr; ag += pg; ab += pb;
    }
    if (wsum <= 0 || n == 0) return 0;
    double cr = r / wsum, cg = g / wsum, cb = b / wsum;
    if (wsum < 0.6) {  // a grey cover: fall back to its plain average, kept neutral
        const double k = (double)(n + 2) / 3.0;
        cr = ar / k; cg = ag / k; cb = ab / k;
    }
    const double mx = std::max({cr, cg, cb});
    if (mx < 0.62 && mx > 0.001) { const double k = 0.62 / mx; cr *= k; cg *= k; cb *= k; }
    auto q = [](double v) { return (uint32_t)std::clamp((int)(v * 255.0 + 0.5), 0, 255); };
    return (q(cr) << 16) | (q(cg) << 8) | q(cb);
}

std::wstring LowerW(std::wstring s) {
    for (auto& ch : s) ch = (wchar_t)towlower(ch);
    return s;
}

// "Spotify.exe" / "Pkg_hash!Spotify" / "MSEdge" / a browser's hex id -> a short name for a pill
std::wstring AppLabel(std::wstring id) {
    const size_t bang = id.rfind(L'!');
    if (bang != std::wstring::npos) id = id.substr(bang + 1);
    const size_t slash = id.find_last_of(L"\\/");
    if (slash != std::wstring::npos) id = id.substr(slash + 1);
    std::wstring l = LowerW(id);
    if (l.size() > 4 && l.compare(l.size() - 4, 4, L".exe") == 0) { id.erase(id.size() - 4); l.erase(l.size() - 4); }
    if (l == L"msedge") return L"Edge";
    if (l == L"chrome") return L"Chrome";
    if (l.find(L"brave") != std::wstring::npos) return L"Brave";
    if (l.find(L"firefox") != std::wstring::npos) return L"Firefox";
    if (l.find(L"spotify") != std::wstring::npos) return L"Spotify";
    if (l.find(L"opera") != std::wstring::npos) return L"Opera";
    if (l.find(L"vivaldi") != std::wstring::npos) return L"Vivaldi";
    if (l.size() >= 12 && std::all_of(l.begin(), l.end(), [](wchar_t ch) { return iswxdigit(ch) != 0; })) return L"Firefox";  // its id is a hex string
    const size_t dot = id.rfind(L'.');
    if (dot != std::wstring::npos && dot + 1 < id.size()) id = id.substr(dot + 1);
    if (id.size() > 14) id.resize(14);
    if (!id.empty()) id[0] = (wchar_t)towupper(id[0]);
    return id;
}

int64_t ToMs(winrt::Windows::Foundation::TimeSpan t) {
    return std::chrono::duration_cast<std::chrono::milliseconds>(t).count();
}
}  // namespace

struct MediaSession::Impl {
    HWND owner = nullptr;
    std::thread th;
    HANDLE stopEv = nullptr;
    std::mutex work;           // serialises session changes and refreshes
    std::mutex ctlMu;          // guards `ctl`, so a button press never waits for a slow refresh
    GlobalSystemMediaTransportControlsSession ctl{nullptr};  // copy of `cur` for the transport buttons
    mutable std::mutex mu;     // guards `info`
    MediaInfo info;
    std::atomic<bool> pending{false};
    std::atomic<int> stage{0};         // 0 starting, 1 manager ok, 2 session found, 3 no session, 9 thread ended
    std::atomic<int32_t> lastHr{0};    // last WinRT error
    std::atomic<int> refreshes{0};
    GlobalSystemMediaTransportControlsSessionManager mgr{nullptr};
    GlobalSystemMediaTransportControlsSession cur{nullptr};
    winrt::event_token tkSess{}, tkProps{}, tkPlay{}, tkTime{}, tkList{};
    std::wstring pick;                                  // the player the user chose ("" = Windows' current one); under `work`
    std::vector<GlobalSystemMediaTransportControlsSession> all;  // every listed player, for their play/pause buttons; under ctlMu
    std::vector<std::pair<GlobalSystemMediaTransportControlsSession, winrt::event_token>> subs;  // play-state watchers on each; under `work`
    mutable std::mutex srcMu;
    std::vector<MediaSource> sources;
    std::wstring trackKey;

    GlobalSystemMediaTransportControlsSession Ctl() {
        std::lock_guard<std::mutex> g(ctlMu);
        return ctl;
    }

    void Publish(MediaInfo&& n) {
        {
            std::lock_guard<std::mutex> g(mu);
            info = std::move(n);
        }
        if (owner && !pending.exchange(true)) PostMessageW(owner, WM_MEDIA, 0, 0);
    }

    void RefreshLocked(bool props) {
        ++refreshes;
        MediaInfo prev;
        {
            std::lock_guard<std::mutex> g(mu);
            prev = info;
        }
        MediaInfo n;
        if (!cur) {
            trackKey.clear();
            n.artGen = prev.artGen + (prev.art ? 1 : 0);
            Publish(std::move(n));
            return;
        }
        n.art = prev.art;
        n.artW = prev.artW;
        n.artH = prev.artH;
        n.artGen = prev.artGen;
        n.accent = prev.accent;
        try {
            auto pb = cur.GetPlaybackInfo();
            n.playing = pb.PlaybackStatus() == GlobalSystemMediaTransportControlsSessionPlaybackStatus::Playing;
            auto c = pb.Controls();
            n.canPlay = c.IsPlayEnabled() || c.IsPauseEnabled();
            n.canNext = c.IsNextEnabled();
            n.canPrev = c.IsPreviousEnabled();
            n.canShuffle = c.IsShuffleEnabled();
            n.canRepeat = c.IsRepeatEnabled();
            if (auto sh = pb.IsShuffleActive()) n.shuffle = sh.Value();
            if (auto rp = pb.AutoRepeatMode()) {
                const auto mode = rp.Value();
                n.repeat = mode == winrt::Windows::Media::MediaPlaybackAutoRepeatMode::Track ? 1
                         : mode == winrt::Windows::Media::MediaPlaybackAutoRepeatMode::List ? 2 : 0;
            }
            n.srcApp = cur.SourceAppUserModelId().c_str();
            auto tl = cur.GetTimelineProperties();
            n.durMs = std::max<int64_t>(0, ToMs(tl.EndTime()) - ToMs(tl.StartTime()));
            n.posMs = std::max<int64_t>(0, ToMs(tl.Position()) - ToMs(tl.StartTime()));
            if (n.durMs <= 0 && !props && prev.active) n.durMs = prev.durMs;  // a seek can briefly report no length: keep the bar
            if (n.playing) {  // Position is a snapshot taken at LastUpdatedTime
                const int64_t age = ToMs(winrt::clock::now() - tl.LastUpdatedTime());
                if (age > 0 && age < 6 * 3600 * 1000) n.posMs += age;
            }
            if (n.durMs > 0) n.posMs = std::min(n.posMs, n.durMs);
            n.stampMs = GetTickCount64();

            if (props || prev.title.empty()) {
                auto mp = cur.TryGetMediaPropertiesAsync().get();
                n.title = mp.Title().c_str();
                n.artist = mp.Artist().c_str();
                const std::wstring key = n.title + L"\x1f" + n.artist + L"\x1f" + std::wstring(mp.AlbumTitle().c_str());
                if (key != trackKey || (!prev.art && props)) {
                    const bool newTrack = key != trackKey;
                    trackKey = key;
                    if (newTrack) { n.art = nullptr; n.artW = n.artH = 0; }  // the old colour stays until the new art arrives, so the glow glides instead of blinking
                    try {
                        auto thumb = mp.Thumbnail();
                        if (!thumb && newTrack) n.accent = 0;  // this track has no art at all: no colour either
                        if (thumb) {
                            auto st = thumb.OpenReadAsync().get();
                            auto px = std::make_shared<std::vector<uint8_t>>();
                            if (DecodeArt(st, *px)) {
                                n.accent = AccentOf(*px);
                                n.art = std::move(px);
                                n.artW = n.artH = (int)kArtPx;
                            }
                        }
                    } catch (winrt::hresult_error const&) {}
                    if (newTrack || n.art) n.artGen = prev.artGen + 1;
                }
            } else {
                n.title = prev.title;
                n.artist = prev.artist;
            }
            n.active = !n.title.empty();
        } catch (winrt::hresult_error const& e) {
            lastHr = (int32_t)e.code().value;
            n.active = false;
        }
        Publish(std::move(n));
    }

    void Refresh(bool props) {
        std::lock_guard<std::mutex> g(work);
        RefreshLocked(props);
    }

    // The list of players (call with `work` held).
    void RebuildSourcesLocked() {
        std::vector<MediaSource> out;
        std::vector<GlobalSystemMediaTransportControlsSession> sess;
        for (auto& p : subs) {
            try { p.first.PlaybackInfoChanged(p.second); } catch (winrt::hresult_error const&) {}
        }
        subs.clear();
        std::wstring curId;
        try { if (cur) curId = cur.SourceAppUserModelId().c_str(); } catch (winrt::hresult_error const&) {}
        try {
            for (auto const& s : mgr.GetSessions()) {
                MediaSource m;
                m.id = s.SourceAppUserModelId().c_str();
                try {
                    auto mp = s.TryGetMediaPropertiesAsync().get();
                    m.title = mp.Title().c_str();
                    m.artist = mp.Artist().c_str();
                } catch (winrt::hresult_error const&) {}
                try { m.playing = s.GetPlaybackInfo().PlaybackStatus() == GlobalSystemMediaTransportControlsSessionPlaybackStatus::Playing; } catch (winrt::hresult_error const&) {}
                if (m.title.empty()) continue;
                m.app = AppLabel(m.id);
                m.selected = !curId.empty() && m.id == curId;
                out.push_back(std::move(m));
                sess.push_back(s);
                subs.emplace_back(s, s.PlaybackInfoChanged([this](auto&&, auto&&) { RebuildSources(); }));
            }
        } catch (winrt::hresult_error const& e) {
            lastHr = (int32_t)e.code().value;
        }
        {
            std::lock_guard<std::mutex> g(ctlMu);
            all = std::move(sess);
        }
        {
            std::lock_guard<std::mutex> g(srcMu);
            sources = std::move(out);
        }
    }

    void RebuildSources() {
        {
            std::lock_guard<std::mutex> g(work);
            RebuildSourcesLocked();
        }
        if (owner && !pending.exchange(true)) PostMessageW(owner, WM_MEDIA, 0, 0);
    }

    void Attach() {
        std::lock_guard<std::mutex> g(work);
        try {
            if (cur) {
                cur.MediaPropertiesChanged(tkProps);
                cur.PlaybackInfoChanged(tkPlay);
                cur.TimelinePropertiesChanged(tkTime);
            }
        } catch (winrt::hresult_error const&) {}
        cur = nullptr;
        try {
            if (!pick.empty()) {  // the player the user chose, as long as it is still there
                for (auto const& s : mgr.GetSessions())
                    if (pick == s.SourceAppUserModelId().c_str()) { cur = s; break; }
                if (!cur) pick.clear();
            }
            if (!cur) cur = mgr.GetCurrentSession();
            stage = cur ? 2 : 3;
            if (cur) {
                tkProps = cur.MediaPropertiesChanged([this](auto&&, auto&&) { Refresh(true); });
                tkPlay = cur.PlaybackInfoChanged([this](auto&&, auto&&) { Refresh(false); });
                tkTime = cur.TimelinePropertiesChanged([this](auto&&, auto&&) { Refresh(false); });
            }
        } catch (winrt::hresult_error const& e) {
            lastHr = (int32_t)e.code().value;
            cur = nullptr;
        }
        {
            std::lock_guard<std::mutex> cg(ctlMu);
            ctl = cur;
        }
        trackKey.clear();
        RebuildSourcesLocked();
        RefreshLocked(true);
    }

    void Run() {
        winrt::init_apartment(winrt::apartment_type::multi_threaded);
        try {
            mgr = GlobalSystemMediaTransportControlsSessionManager::RequestAsync().get();
            stage = 1;
            tkSess = mgr.CurrentSessionChanged([this](auto&&, auto&&) {  // something new took over: follow it
                {
                    std::lock_guard<std::mutex> g(work);
                    pick.clear();
                }
                Attach();
            });
            tkList = mgr.SessionsChanged([this](auto&&, auto&&) { Attach(); });
            Attach();
            WaitForSingleObject(stopEv, INFINITE);
            std::lock_guard<std::mutex> g(work);
            try {
                if (cur) {
                    cur.MediaPropertiesChanged(tkProps);
                    cur.PlaybackInfoChanged(tkPlay);
                    cur.TimelinePropertiesChanged(tkTime);
                }
                mgr.CurrentSessionChanged(tkSess);
                mgr.SessionsChanged(tkList);
                for (auto& p : subs) p.first.PlaybackInfoChanged(p.second);
                subs.clear();
            } catch (winrt::hresult_error const&) {}
            cur = nullptr;
            mgr = nullptr;
        } catch (winrt::hresult_error const& e) {
            lastHr = (int32_t)e.code().value;
        }
        stage = 9;
        winrt::uninit_apartment();
    }
};

MediaSession::MediaSession() : p_(new Impl) {}
MediaSession::~MediaSession() { Stop(); }

void MediaSession::Start(HWND owner) {
    if (p_->th.joinable()) return;
    p_->owner = owner;
    p_->stopEv = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    p_->th = std::thread([this] { p_->Run(); });
}

void MediaSession::Stop() {
    if (!p_->th.joinable()) return;
    p_->owner = nullptr;
    SetEvent(p_->stopEv);
    p_->th.join();
    CloseHandle(p_->stopEv);
    p_->stopEv = nullptr;
}

std::wstring MediaSession::Debug() const {
    wchar_t b[64];
    swprintf_s(b, L"media s%d r%d e%08X", p_->stage.load(), p_->refreshes.load(), (unsigned)p_->lastHr.load());
    return b;
}

MediaInfo MediaSession::Get() {
    p_->pending = false;
    std::lock_guard<std::mutex> g(p_->mu);
    return p_->info;
}

void MediaSession::PlayPause() {
    auto c = p_->Ctl();
    try { if (c) (void)c.TryTogglePlayPauseAsync(); } catch (winrt::hresult_error const&) {}
}
void MediaSession::Next() {
    auto c = p_->Ctl();
    try { if (c) (void)c.TrySkipNextAsync(); } catch (winrt::hresult_error const&) {}
}
void MediaSession::Prev() {
    auto c = p_->Ctl();
    try { if (c) (void)c.TrySkipPreviousAsync(); } catch (winrt::hresult_error const&) {}
}
void MediaSession::SetShuffle(bool on) {
    auto c = p_->Ctl();
    try { if (c) (void)c.TryChangeShuffleActiveAsync(on); } catch (winrt::hresult_error const&) {}
}
void MediaSession::SetRepeat(int mode) {
    auto c = p_->Ctl();
    using M = winrt::Windows::Media::MediaPlaybackAutoRepeatMode;
    try { if (c) (void)c.TryChangeAutoRepeatModeAsync(mode == 1 ? M::Track : mode == 2 ? M::List : M::None); } catch (winrt::hresult_error const&) {}
}
void MediaSession::SeekMs(int64_t ms) {
    auto c = p_->Ctl();
    try { if (c) (void)c.TryChangePlaybackPositionAsync(ms * 10000); } catch (winrt::hresult_error const&) {}
}

std::vector<MediaSource> MediaSession::Sources() {
    std::lock_guard<std::mutex> g(p_->srcMu);
    return p_->sources;
}

void MediaSession::Select(const std::wstring& id) {
    {
        std::lock_guard<std::mutex> g(p_->work);
        p_->pick = id;
    }
    std::thread([this] {  // Attach waits on WinRT calls, which the UI thread must not do
        try { winrt::init_apartment(winrt::apartment_type::multi_threaded); } catch (...) {}
        p_->Attach();
    }).detach();
}

void MediaSession::PlayPauseSource(const std::wstring& id) {
    GlobalSystemMediaTransportControlsSession s{nullptr};
    {
        std::lock_guard<std::mutex> g(p_->ctlMu);
        for (auto const& x : p_->all) {
            try {
                if (id == x.SourceAppUserModelId().c_str()) { s = x; break; }
            } catch (winrt::hresult_error const&) {}
        }
    }
    try { if (s) (void)s.TryTogglePlayPauseAsync(); } catch (winrt::hresult_error const&) {}
}
