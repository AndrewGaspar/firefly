// Capture the original inputs before Streamline changes their states. Run
// the compute pass only inside NGX evaluation, where Streamline or the game
// already restores the descriptor heaps and compute bindings on return.
#include "dlss_motion_gpu.h"
#include "motion_gpu.h"
#include "axial_pair.h"
#include "log.h"
#include <array>
#include <atomic>
#include <mutex>

namespace dlss::motion {
namespace {
using namespace Microsoft::WRL;
using Texture = ComPtr<ID3D12Resource>;
using List = ID3D12GraphicsCommandList;
using Queue = ID3D12CommandQueue;
constexpr GUID marker{0x85234273,0xdc76,0x4bf3,{0x84,0xc6,0xd4,0x30,0xf5,0xa1,0xc1,0x36}};
constexpr auto read = D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE;

bool enabled() {
    static const bool on = [] {
        wchar_t v[2]{};
        // A separate bypass allows comparing the SR history while keeping
        // the later NR and frame-generation inputs unchanged.
        const bool bypass = GetEnvironmentVariableW(L"QUIVER_SR_MOTION_REPAIR", v, 2) == 1 && *v == L'0';
        if (bypass) modLog("DLSS motion disabled by QUIVER_SR_MOTION_REPAIR=0");
        return !bypass && ::motion::enabled();
    }();
    return on;
}

struct Tag {
    Texture texture;
    D3D12_RESOURCE_STATES state{};
    UINT width{}, height{};
    bool valid(bool mv) const {
        if (!texture || !width || !height) return false;
        auto d = texture->GetDesc();
        return d.Dimension == D3D12_RESOURCE_DIMENSION_TEXTURE2D &&
            d.Width == width && d.Height == height && d.DepthOrArraySize == 1 &&
            d.SampleDesc.Count == 1 && d.MipLevels == 1 &&
            (mv ? d.Format == DXGI_FORMAT_R16G16_FLOAT :
             d.Format == DXGI_FORMAT_D32_FLOAT_S8X24_UINT || d.Format == DXGI_FORMAT_R32G8X24_TYPELESS);
    }
    bool allocate(ID3D12Device* dev, Texture& dst, bool mv) const {
        if (dst && dst->GetDesc().Width == width && dst->GetDesc().Height == height) return true;
        D3D12_RESOURCE_DESC d{};
        d.Dimension = D3D12_RESOURCE_DIMENSION_TEXTURE2D;
        d.Width = width;
        d.Height = height;
        d.DepthOrArraySize = d.MipLevels = d.SampleDesc.Count = 1;
        d.Format = mv ? DXGI_FORMAT_R16G16_FLOAT : DXGI_FORMAT_R32G8X24_TYPELESS;
        D3D12_HEAP_PROPERTIES heap{};
        heap.Type = D3D12_HEAP_TYPE_DEFAULT;
        heap.CreationNodeMask = heap.VisibleNodeMask = 1;
        Texture next;
        if (FAILED(dev->CreateCommittedResource(&heap, D3D12_HEAP_FLAG_NONE, &d, read, nullptr,
                                                IID_PPV_ARGS(&next)))) return false;
        dst = std::move(next);
        return true;
    }
    void copy(List* list, ID3D12Resource* dst) const {
        D3D12_RESOURCE_BARRIER b[2]{};
        b[0].Transition = {dst, 0, read, D3D12_RESOURCE_STATE_COPY_DEST};
        b[1].Transition = {texture.Get(), 0, state, D3D12_RESOURCE_STATE_COPY_SOURCE};
        UINT count = state == D3D12_RESOURCE_STATE_COPY_SOURCE ? 1 : 2;
        list->ResourceBarrier(count, b);
        D3D12_TEXTURE_COPY_LOCATION to{}, from{};
        to.pResource = dst;
        from.pResource = texture.Get();
        list->CopyTextureRegion(&to, 0, 0, 0, &from, nullptr);
        for (auto& barrier : b) std::swap(barrier.Transition.StateBefore, barrier.Transition.StateAfter);
        list->ResourceBarrier(count, b);
    }
};

struct Guides {
    UINT64 number{};
    Tag depth, mv;
};
struct View {
    Texture depth, mv;
    eyes::Frame eye{};
    fg::Camera camera{};
    ::motion::View inputs() const { return {eye, camera, depth.Get(), mv.Get()}; }
};
struct Pair : Lease {
    ::motion::Slot descriptors;
    View eye[2];
};
struct State {
    std::mutex mutex;
    ComPtr<Queue> queue;
    ComPtr<ID3D12Device> device;
    ComPtr<ID3D12Fence> fence;
    ::motion::Recorder recorder;
    Pair pairs[3]{};
    fg::ViewHistory cameras;
    std::array<Guides, 8> guides{};
    UINT64 next{}, signal{}, epoch{};
    std::atomic<unsigned> waiting{};
    bool stopped{};
    std::atomic_bool dirty{};
    void clear() {
        cameras.clear();
        guides = {};
        ++epoch;
    }
    void stop(const char* reason) {
        if (!stopped) modLog("DLSS motion disabled: %s", reason);
        stopped = true;
        clear();
    }
};
// Avoid releasing D3D objects under the loader lock. On a cancelled list
// keep its private slot pinned. Never infer retirement from frame numbers.
State& state() {
    static auto* s = new State;
    return *s;
}

ID3D12Resource* record(UINT64 token, List* list) {
    auto& s = state();
    std::lock_guard lock(s.mutex);
    UINT64 id{};
    UINT size = sizeof id;
    if (s.stopped || FAILED(list->GetPrivateData(marker, &size, &id)) || size != sizeof id || id != token) {
        if (trace()) modLog("DLSS motion skipped=list-marker pending=%llu seen=%llu", token, id);
        return nullptr;
    }
    for (auto& pair : s.pairs) {
        if (pair.pending != id || pair.epoch != s.epoch || pair.left) continue;
        const auto& mv = pair.eye[1].mv;
        const auto size = mv->GetDesc();
        const auto number = pair.eye[0].eye.pair;
        auto& prior = s.pairs[(number - 1) % std::size(s.pairs)];
        const auto& old = prior.eye[0];
        const auto& current = pair.eye[0];
        // No frame arithmetic substitutes for queue completion. A prior
        // pair must have been accepted by both NGX handles and submitted
        // successfully on this same queue, without a pause, resize or gap.
        const auto done = s.fence->GetCompletedValue();
        if (done == UINT64_MAX) { s.stop("device removed"); return nullptr; }
        const bool use = historyHeadroom(s.signal, done) && pair.accepted == 1 &&
            prior.usable(s.epoch, GetTickCount64()) &&
            consecutive(old.eye, current.eye) && consecutive(prior.eye[1].eye, pair.eye[1].eye) &&
            stableLens(old.camera, current.camera, old.eye.headScale, current.eye.headScale) &&
            old.depth && prior.eye[1].depth &&
            old.depth->GetDesc().Width == size.Width && old.depth->GetDesc().Height == size.Height;
        ::motion::History prev{};
        if (use) {
            const auto& c = old.camera;
            prev = {{old.depth.Get(), prior.eye[1].depth.Get()}, c.jitter[0], c.jitter[1],
                    c.matrices[0][10], c.matrices[0][14], &old.camera, &prior.eye[1].camera};
        }
        auto* output = s.recorder.record(s.device.Get(), list, pair.descriptors, current.inputs(),
            pair.eye[1].inputs(), UINT(size.Width), size.Height, use ? &prev : nullptr);
        if (output && use) prior.borrower = id;
        if (trace()) modLog("SR axial pair=%llu prior=%llu bound=%d id=%llu priorFence=%llu lag=%llu precise=%d",
                            number, old.eye.pair, int(use && output), id, prior.fence, s.signal - done,
                            int(pair.descriptors.precise));
        return output;
    }
    return nullptr;
}

void evaluated(UINT64 token, List* list, const eyes::Frame& frame) {
    if (!token || !list || frame.eye > 1) return;
    auto& s = state();
    std::lock_guard lock(s.mutex);
    UINT64 listToken{};
    UINT size = sizeof listToken;
    if (s.stopped || FAILED(list->GetPrivateData(marker, &size, &listToken)) ||
        size != sizeof listToken) return;
    auto& pair = s.pairs[frame.pair % std::size(s.pairs)];
    pair.accept(token, listToken, s.epoch, pair.eye[frame.eye].eye, frame, GetTickCount64());
}
} // namespace

bool tracking() { return enabled(); }

void track(Queue* queue) {
    if (!queue || !enabled()) return;
    auto& s = state();
    std::lock_guard lock(s.mutex);
    if (!s.stopped && s.queue.Get() == queue) return;
    if (s.queue) {
        s.clear();
        auto done = s.fence ? s.fence->GetCompletedValue() : 0;
        for (auto& pair : s.pairs)
            // A removed device cannot finish work or block a replacement
            // queue. Never reuse any resources from the removed device.
            if (done != UINT64_MAX && !pair.idle(done))
                return s.stop("queue changed with pending work");
        for (auto& pair : s.pairs) pair = {};
        s.recorder = {};
        s.waiting = 0;
        s.device.Reset();
        s.fence.Reset();
    }
    s.queue = queue;
    if (FAILED(queue->GetDevice(IID_PPV_ARGS(&s.device))) ||
        FAILED(s.device->CreateFence(0, D3D12_FENCE_FLAG_NONE, IID_PPV_ARGS(&s.fence))))
        return s.stop("device");
    s.stopped = false;
    modLog("DLSS motion tracking queue=%p", queue);
}

void resize() {
    if (!enabled()) return;
    auto& s = state();
    if (!s.dirty.load(std::memory_order_relaxed)) return;
    std::lock_guard lock(s.mutex);
    s.clear();
    if (!s.fence || s.stopped) return;
    // Resize or leaving camera stereo invalidates the inter-eye link.
    // Reclaim only fully submitted, retired resources. An abandoned list
    // keeps at most its own bounded private slot.
    const auto done = s.fence->GetCompletedValue();
    if (done == UINT64_MAX) { s.stop("device removed"); return; }
    s.recorder.retryAllocation();
    s.dirty = false;
    for (auto& pair : s.pairs) {
        if (!pair.idle(done)) s.dirty = true;
        else pair = {};
    }
}

void camera(const void* payload, UINT viewport, bool modern, const eyes::Frame& frame) {
    if (!frame.stereo || viewport || !enabled()) return;
    auto& s = state();
    std::lock_guard lock(s.mutex);
    if (!s.fence || s.stopped) return;
    s.dirty = true;
    s.cameras.record(payload, viewport, modern, frame);
}

void tag(UINT type, ID3D12Resource* texture, UINT stateBits, UINT w, UINT h, UINT viewport,
         const eyes::Frame& frame) {
    if (!frame.stereo || viewport || !enabled()) return;
    auto& s = state();
    std::lock_guard lock(s.mutex);
    if (!s.fence || s.stopped || type > 1) return;
    s.dirty = true;
    auto& g = s.guides[frame.number % s.guides.size()];
    if (g.number != frame.number) g = {frame.number, {}, {}};
    (type ? g.mv : g.depth) = {texture, D3D12_RESOURCE_STATES(stateBits), w, h};
}

Input capture(List* list, UINT viewport, const eyes::Frame& frame) {
    if (!frame.stereo || !frame.pair || frame.eye > 1 || viewport || !enabled()) return {};
    auto& s = state();
    std::lock_guard lock(s.mutex);
    auto skip = [&](const char* reason) -> Input {
        if (frame.eye) skipped(frame.pair, reason);
        return {};
    };
    auto g = std::exchange(s.guides[frame.number % s.guides.size()], Guides{});
    fg::Camera view;
    if (!s.fence || s.stopped || frame.retired || frame.reset || frame.suppress ||
        !list || list->GetType() != D3D12_COMMAND_LIST_TYPE_DIRECT ||
        !s.cameras.take(viewport, frame, view) || view.reset == 1) return skip("camera");
    if (g.number != frame.number || !g.depth.valid(false) || !g.mv.valid(true) ||
        g.depth.width != g.mv.width || g.depth.height != g.mv.height) return skip("tags");
    auto& pair = s.pairs[frame.pair % std::size(s.pairs)];
    if (pair.pending || pair.borrower) return skip("pending-list");
    auto done = s.fence->GetCompletedValue();
    if (done == UINT64_MAX) { s.stop("device removed"); return {}; }
    if (frame.eye) {
        // The left list is already ordered on the direct queue. The right
        // can consume its private copies without waiting for GPU retirement.
        const auto& left = pair.eye[0];
        if (!pair.left || !left.mv || !left.depth || pair.epoch != s.epoch || left.eye.pair != frame.pair ||
            left.eye.number + 1 != frame.number || left.mv->GetDesc().Width != g.mv.width ||
            left.mv->GetDesc().Height != g.mv.height) return skip("left");
    } else {
        if (!pair.idle(done) || pair.eye[0].eye.pair == frame.pair) return {};
        pair.left = false;
        pair.accepted = 0;
        pair.acceptedAt = 0;
    }
    auto& dst = pair.eye[frame.eye];
    if (!g.depth.allocate(s.device.Get(), dst.depth, false) ||
        !g.mv.allocate(s.device.Get(), dst.mv, true)) return skip("allocation");
    const UINT64 id = ++s.next;
    if (FAILED(list->SetPrivateData(marker, sizeof id, &id))) return skip("marker");
    g.depth.copy(list, dst.depth.Get());
    g.mv.copy(list, dst.mv.Get());
    dst.eye = frame;
    dst.camera = view;
    pair.left = !frame.eye;
    pair.epoch = s.epoch;
    pair.pending = id;
    ++s.waiting;
    return {id, frame, g.depth.texture.Get(), g.mv.texture.Get(), g.mv.width, g.mv.height,
            frame.eye ? record : nullptr, evaluated};
}

void submitted(Queue* queue, UINT count, ID3D12CommandList* const* lists) {
    if (!enabled()) return;
    auto& s = state();
    if (!s.waiting.load() || !lists) return;
    for (UINT i = 0; i < count; ++i) {
        UINT64 id{};
        UINT size = sizeof id;
        if (!lists[i] || FAILED(lists[i]->GetPrivateData(marker, &size, &id)) || size != sizeof id || !id)
            continue;
        std::lock_guard lock(s.mutex);
        if (s.stopped) return;
        for (auto& pair : s.pairs) {
            if (pair.pending != id) continue;
            if (!queue || queue != s.queue.Get() || FAILED(queue->Signal(s.fence.Get(), ++s.signal)))
                return s.stop("unexpected queue or failed fence");
            // Retire every texture read in this list at the same fence,
            // including the previous pair's two depth resources. On any
            // failed or abandoned submission both slots remain pinned.
            for (auto& slot : s.pairs) slot.submitted(id, s.signal);
            --s.waiting;
            break;
        }
    }
}
} // namespace dlss::motion
