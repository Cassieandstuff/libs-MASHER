#include <RE/Skyrim.h>
#include <SKSE/SKSE.h>

#include <masher/Abi.h>
#include <masher/Masher.h>

#include "core/Buffer.h"
#include "core/Relink.h"
#include "core/Rendezvous.h"
#include "core/Takeover.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cstddef>
#include <format>
#include <mutex>
#include <string>
#include <string_view>
#include <vector>

/// @file
/// @brief The game side of Masher.h: this copy's client, and the dispatch hook with its host when this copy owns it.

namespace masher {

    namespace {

        /// @brief The dispatch: the CALL of BSTEventSource<InputEvent*>::SendEvent (0x140cd9e00) in
        ///        BSInputDeviceManager::PollInputDevices (0x140cd8f40), AE id 68617 + 0x7b (1.6.1170). It runs after the
        ///        devices filled the queue and ControlMap updated and before the queue is cleared; every InputEvent sink
        ///        (PlayerControls, menus, the camera) sees the list only through it.
        /// @note  The same pin as CB's engine registry row PollInputDevices_DispatchCall. No SE or VR pin.
        /// @note  Its own call detour rather than a hook registry: it is one address, a copy must hook it inside any
        ///        plugin without that plugin's hook library, and the sharing between plugins is the host's job.
        ///        write_call chains with any other mod that rewrote the same CALL: their target becomes the original.
        constexpr std::uint64_t  kDispatchId     = 68617;
        constexpr std::ptrdiff_t kDispatchOffset = 0x7b;

        using DispatchFn = void (*)(RE::BSInputDeviceManager*, RE::InputEvent* const*);

        constexpr std::uint32_t kMaxClients  = 16;
        constexpr std::uint32_t kMaxInjected = 32;

        double Now() { return std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count(); }

        // ── This copy ────────────────────────────────────────────────────────────────────────────────

        Options                    g_options;
        bool                       g_initialised = false;
        std::atomic<Role>          g_role{ Role::None };
        const abi::Host*           g_host = nullptr;   ///< set once in Init, before any dispatch reaches this copy
        std::atomic<std::uint64_t> g_dispatches{ 0 };
        std::atomic<std::uint32_t> g_context{ kNoContext };
        std::atomic<bool>          g_gameplay{ false };
        std::atomic<bool>          g_seenDispatch{ false };

        /// @brief A takeover's state and the two events its replays hand the game.
        /// @note  The replay events are allocated once on the game's heap (ButtonEvent::Create) and reused: they only
        ///        ever live in the one list a dispatch is handed, never in the device manager's queue.
        struct Slot {
            core::Takeover    machine;
            bool              live = false;
            RE::BSFixedString userEvent;   ///< the press's user event, as the device manager mapped it
            RE::ButtonEvent*  down = nullptr;
            RE::ButtonEvent*  up   = nullptr;
        };

        std::mutex        g_lock;   ///< the buffer and the slots: written in the dispatch, read from any thread
        core::Buffer      g_buffer;
        std::vector<Slot> g_slots;  ///< TakeoverId = index + 1; never shrinks

        /// @brief One dispatch's verdicts, written by Observe and read by Claims / Injected. Main thread only.
        std::vector<const RE::InputEvent*> g_claimed;
        std::vector<RE::InputEvent*>       g_injected;
        std::vector<core::Raw>             g_raw;

        void Log(LogLevel level, const std::string& message)
        {
            if (g_options.log) g_options.log(level, message.c_str());
        }

        /// @note The engine pushes a menu's context when the menu opens (if it maps input) and pops it on close; the
        ///       top is what the next event will be matched against. A focused text field raises textEntryCount.
        void ReadContext(std::uint32_t& context, bool& gameplay)
        {
            context  = kNoContext;
            gameplay = false;
            auto* map = RE::ControlMap::GetSingleton();
            if (!map) return;
            const auto& data = map->GetRuntimeData();
            if (data.contextPriorityStack.empty()) return;
            context  = static_cast<std::uint32_t>(data.contextPriorityStack.back());
            gameplay = context == static_cast<std::uint32_t>(RE::UserEvents::INPUT_CONTEXT_ID::kGameplay) && data.textEntryCount == 0;
        }

        /// @brief What a taker is handed: presses, releases and typed characters, as UI code wants them.
        bool ToEvent(const RE::InputEvent* e, Event& out)
        {
            out.device = static_cast<Device>(e->GetDevice());
            if (const auto* c = e->AsCharEvent()) {
                out.kind = Event::Kind::Char;
                out.code = c->keyCode;
                out.down = true;
                return true;
            }
            const auto* b = e->AsButtonEvent();
            if (!b || !b->HasIDCode()) return false;
            if (!b->IsDown() && !b->IsUp()) return false;
            out.kind = Event::Kind::Button;
            out.code = b->GetIDCode();
            out.down = b->IsDown();
            return true;
        }

        bool ToRaw(const RE::InputEvent* e, core::Raw& out)
        {
            out.device = static_cast<Device>(e->GetDevice());
            switch (e->GetEventType()) {
            case RE::INPUT_EVENT_TYPE::kButton: {
                const auto* b = e->AsButtonEvent();
                out.kind = core::Raw::Kind::Button;
                out.code = b->GetIDCode();
                out.down = b->IsDown();
                out.up   = b->IsUp();
                return true;
            }
            case RE::INPUT_EVENT_TYPE::kThumbstick: {
                const auto* t = static_cast<const RE::ThumbstickEvent*>(e);
                out.kind  = core::Raw::Kind::Stick;
                out.right = t->IsRight();
                out.x     = t->xValue;
                out.y     = t->yValue;
                return true;
            }
            case RE::INPUT_EVENT_TYPE::kMouseMove: {
                const auto* m = static_cast<const RE::MouseMoveEvent*>(e);
                out.kind = core::Raw::Kind::MouseMove;
                out.x    = static_cast<float>(m->mouseInputX);
                out.y    = static_cast<float>(m->mouseInputY);
                return true;
            }
            default:
                return false;
            }
        }

        /// @brief The slot's replayed press (`down`) or release, made ready for this dispatch.
        RE::InputEvent* Replay(Slot& s, bool down, double now)
        {
            RE::ButtonEvent*& ev = down ? s.down : s.up;
            if (!ev) ev = RE::ButtonEvent::Create(static_cast<RE::INPUT_DEVICE>(s.machine.key.device), s.userEvent, s.machine.key.code, 0.0f, 0.0f);
            if (!ev) return nullptr;
            ev->SetUserEvent(s.userEvent);
            /// @note A release is value 0 after a held time (ButtonEvent::IsUp): the hold it replays, at least a hair.
            ev->GetRuntimeData().value        = down ? 1.0f : 0.0f;
            ev->GetRuntimeData().heldDownSecs = down ? 0.0f : (std::max)(0.001f, static_cast<float>(now - s.machine.downAt));
            ev->next = nullptr;
            return ev;
        }

        void Takeovers(const RE::InputEvent* e, double now, bool gameplay, bool swallowed)
        {
            const auto* b = e->AsButtonEvent();
            if (!b) return;
            const Key  key{ static_cast<Device>(e->GetDevice()), b->GetIDCode() };
            const bool down = b->IsDown();
            const bool up   = b->IsUp();
            bool       hide = false;
            for (Slot& s : g_slots) {
                if (!s.live || s.machine.key.device != key.device || s.machine.key.code != key.code) continue;
                const bool starting = down && s.machine.phase != core::Takeover::Phase::Taken;
                const auto verdict  = core::Step(s.machine, down, up, now, gameplay, swallowed);
                if (starting && verdict != core::Verdict::Pass) s.userEvent = b->QUserEvent();
                if (verdict != core::Verdict::Pass) hide = true;
                if (verdict == core::Verdict::ClaimReplay && g_injected.size() < kMaxInjected)
                    if (auto* r = Replay(s, true, now)) g_injected.push_back(r);
            }
            if (hide) g_claimed.push_back(e);
        }

        // ── This copy's client ───────────────────────────────────────────────────────────────────────

        bool ClientWantsInput(void*) { return g_options.wantsInput && g_options.wantsInput(); }

        void ClientObserve(void*, const RE::InputEvent* events, std::uint32_t flags)
        {
            const double now = Now();
            g_dispatches.fetch_add(1, std::memory_order_relaxed);
            std::uint32_t context  = kNoContext;
            bool          gameplay = false;
            ReadContext(context, gameplay);
            g_context.store(context, std::memory_order_relaxed);
            g_gameplay.store(gameplay, std::memory_order_relaxed);
            g_seenDispatch.store(true, std::memory_order_release);

            const bool swallowed = (flags & abi::kSwallowed) != 0;
            if ((flags & abi::kWanted) && g_options.taken) {
                Event ev;
                for (const RE::InputEvent* e = events; e; e = e->next)
                    if (ToEvent(e, ev)) g_options.taken(ev);
            }

            g_claimed.clear();
            g_injected.clear();
            g_raw.clear();
            std::scoped_lock lock(g_lock);
            /// @note A replay's release owed from an earlier dispatch goes first, and waits out swallowed ones.
            if (!swallowed) {
                for (Slot& s : g_slots) {
                    if (!s.machine.pendingUp || g_injected.size() >= kMaxInjected) continue;
                    s.machine.pendingUp = false;
                    if (auto* r = Replay(s, false, now)) g_injected.push_back(r);
                }
            }
            const bool record = g_options.buffer && !swallowed;
            for (const RE::InputEvent* e = events; e; e = e->next) {
                if (!g_slots.empty()) Takeovers(e, now, gameplay, swallowed);
                core::Raw raw;
                if (record && ToRaw(e, raw)) g_raw.push_back(raw);
            }
            /// @note A swallowed dispatch is still a frame, with nothing in it: an overlay's events are not the game's.
            if (g_options.buffer) g_buffer.Record(g_raw.data(), g_raw.size(), now);
        }

        bool ClientClaims(void*, const RE::InputEvent* event)
        {
            return !g_claimed.empty() && std::find(g_claimed.begin(), g_claimed.end(), event) != g_claimed.end();
        }

        std::uint32_t ClientInjected(void*, RE::InputEvent** out, std::uint32_t max)
        {
            const auto n = (std::min)(static_cast<std::uint32_t>(g_injected.size()), max);
            std::copy_n(g_injected.begin(), n, out);
            return n;
        }

        void ClientAfter(void*)
        {
            if (g_options.afterDispatch) g_options.afterDispatch();
        }

        abi::Client g_client;

        // ── The host, when this copy owns the dispatch ───────────────────────────────────────────────

        std::array<const abi::Client*, kMaxClients> g_clients{};
        std::atomic<std::uint32_t>                  g_clientCount{ 0 };
        DispatchFn                                  g_original = nullptr;
        abi::Host                                   g_ownHost;

        /// @brief The smallest Client this host reads: every field of ABI 1.0.
        constexpr std::uint32_t kClientMinSize = static_cast<std::uint32_t>(offsetof(abi::Client, after) + sizeof(void*));

        bool HostHooked() { return g_original != nullptr; }

        bool HostAdd(const abi::Client* c)
        {
            if (!c) return false;
            if (!abi::Compatible(c->major) || c->size < kClientMinSize) {
                Log(LogLevel::Error, std::format("MASHER: refused {}: it carries MASHER ABI v{}.{}, this owner ({}) v{}.{} - its input stays off",
                                         c->name ? c->name : "?", c->major, c->minor, g_options.name, abi::kMajor, abi::kMinor));
                return false;
            }
            const std::uint32_t n = g_clientCount.load(std::memory_order_relaxed);
            if (n >= kMaxClients) {
                Log(LogLevel::Error, std::format("MASHER: refused {}: {} plugins already share the input dispatch", c->name ? c->name : "?", kMaxClients));
                return false;
            }
            g_clients[n] = c;
            g_clientCount.store(n + 1, std::memory_order_release);
            if (c != &g_client) Log(LogLevel::Info, std::format("MASHER: {} joined the input dispatch (ABI v{}.{})", c->name ? c->name : "?", c->major, c->minor));
            return true;
        }

        /// @note One swallow decision for every copy: any client that wants input empties the game's list for all.
        ///       Otherwise the game is handed the device manager's own list untouched, unless a client hides an event
        ///       or adds one; then a relinked list for the one call, and the queue's links put back after it.
        void Detour(RE::BSInputDeviceManager* manager, RE::InputEvent* const* events)
        {
            RE::InputEvent* const head = events ? *events : nullptr;
            const std::uint32_t   n    = g_clientCount.load(std::memory_order_acquire);

            std::array<bool, kMaxClients> wanted{};
            bool                          swallow = false;
            for (std::uint32_t i = 0; i < n; ++i) {
                const abi::Client* c = g_clients[i];
                wanted[i]            = c->wantsInput && c->wantsInput(c->ctx);
                swallow              = swallow || wanted[i];
            }
            for (std::uint32_t i = 0; i < n; ++i) {
                const abi::Client* c = g_clients[i];
                if (c->observe) c->observe(c->ctx, head, (swallow ? abi::kSwallowed : 0u) | (wanted[i] ? abi::kWanted : 0u));
            }
            const auto after = [n] {
                for (std::uint32_t i = 0; i < n; ++i) {
                    const abi::Client* c = g_clients[i];
                    if (c->after) c->after(c->ctx);
                }
            };
            if (swallow) {
                static RE::InputEvent* const none[] = { nullptr };
                g_original(manager, none);
                after();
                return;
            }

            static std::array<RE::InputEvent*, kMaxInjected> extra{};
            std::uint32_t                                     added = 0;
            for (std::uint32_t i = 0; i < n && added < kMaxInjected; ++i) {
                const abi::Client* c = g_clients[i];
                if (c->injected) added += (std::min)(c->injected(c->ctx, extra.data() + added, kMaxInjected - added), kMaxInjected - added);
            }
            const auto hidden = [n](const RE::InputEvent* e) {
                for (std::uint32_t i = 0; i < n; ++i) {
                    const abi::Client* c = g_clients[i];
                    if (c->claims && c->claims(c->ctx, e)) return true;
                }
                return false;
            };
            bool edit = added != 0;
            for (const RE::InputEvent* e = head; e && !edit; e = e->next) edit = hidden(e);
            if (!edit) {
                g_original(manager, events);
                after();
                return;
            }
            static core::Relink<RE::InputEvent> relink;
            RE::InputEvent* const               list[] = { relink.Build(head, hidden, extra.data(), added) };
            g_original(manager, list);
            relink.Restore();
            after();
        }

        bool Attach(std::string& why)
        {
            if (!REL::Module::IsAE()) {
                why = "the dispatch is pinned for AE only";
                return false;
            }
            const std::uintptr_t at = REL::ID(kDispatchId).address() + kDispatchOffset;
            const std::uint8_t   op = *reinterpret_cast<const std::uint8_t*>(at);
            if (op != 0xE8) {
                why = std::format("0x{:X} holds 0x{:02X}, not a CALL", at, op);
                return false;
            }
            /// @note Its own trampoline, so a consumer's SKSE::AllocTrampoline budget never has to count MASHER.
            static SKSE::Trampoline trampoline{ "MASHER" };
            trampoline.create(64);
            g_original = reinterpret_cast<DispatchFn>(trampoline.write_call<5>(at, reinterpret_cast<std::uintptr_t>(&Detour)));
            if (!g_original) why = "the call detour returned no original";
            return g_original != nullptr;
        }

    }  // namespace

    bool Init(const Options& options)
    {
        if (g_initialised) {
            Log(LogLevel::Warn, "MASHER: Init called again - ignored");
            return false;
        }
        g_initialised = true;
        g_options     = options;
        if (!g_options.name) g_options.name = "?";

        g_client.name       = g_options.name;
        g_client.wantsInput = &ClientWantsInput;
        g_client.observe    = &ClientObserve;
        g_client.claims     = &ClientClaims;
        g_client.injected   = &ClientInjected;
        g_client.after      = &ClientAfter;

        g_ownHost.owner  = g_options.name;
        g_ownHost.hooked = &HostHooked;
        g_ownHost.add    = &HostAdd;

        const void* got = core::Claim(core::Process(), &g_ownHost);
        if (!got) {
            Log(LogLevel::Warn, "MASHER: could not make the rendezvous mapping - owning the input dispatch alone");
            got = &g_ownHost;
        }

        if (got == &g_ownHost) {
            g_host = &g_ownHost;
            HostAdd(&g_client);
            std::string why;
            if (Attach(why))
                Log(LogLevel::Info, std::format("MASHER: {} owns the input dispatch (ABI v{}.{})", g_options.name, abi::kMajor, abi::kMinor));
            else
                Log(LogLevel::Warn, std::format("MASHER: input dispatch not hooked - {}; nothing reads or takes input", why));
            g_role.store(Role::Owner);
            return true;
        }

        const auto* host = static_cast<const abi::Host*>(got);
        const char* owner = host->owner ? host->owner : "?";
        if (!abi::Compatible(host->major)) {
            Log(LogLevel::Error, std::format("MASHER: {} owns the input dispatch with MASHER ABI v{}.{}, {} carries v{}.{} - incompatible, "
                                             "{}'s input stays off. Update whichever of the two is older.",
                                     owner, host->major, host->minor, g_options.name, abi::kMajor, abi::kMinor, g_options.name));
            g_role.store(Role::Refused);
            return false;
        }
        if (!host->add || !host->add(&g_client)) {
            Log(LogLevel::Error, std::format("MASHER: {} refused {} (see its log) - {}'s input stays off", owner, g_options.name, g_options.name));
            g_role.store(Role::Refused);
            return false;
        }
        g_host = host;
        g_role.store(Role::Subscriber);
        Log(LogLevel::Info, std::format("MASHER: {} shares {}'s input dispatch (owner ABI v{}.{}, ours v{}.{})", g_options.name, owner, host->major, host->minor,
                                abi::kMajor, abi::kMinor));
        return true;
    }

    Role GetRole() { return g_role.load(); }

    bool Hooked()
    {
        const Role r = g_role.load();
        return (r == Role::Owner || r == Role::Subscriber) && g_host->hooked && g_host->hooked();
    }

    const char* OwnerName()
    {
        const Role r = g_role.load();
        return (r == Role::Owner || r == Role::Subscriber) && g_host->owner ? g_host->owner : "";
    }

    std::uint64_t Dispatches() { return g_dispatches.load(std::memory_order_relaxed); }

    std::uint64_t Frame()
    {
        std::scoped_lock lock(g_lock);
        return g_buffer.Frame();
    }

    bool IsDown(Key key)
    {
        std::scoped_lock lock(g_lock);
        return g_buffer.IsDown(key);
    }

    bool Pressed(Key key, std::uint32_t frames)
    {
        std::scoped_lock lock(g_lock);
        return g_buffer.Pressed(key, frames);
    }

    bool Released(Key key, std::uint32_t frames)
    {
        std::scoped_lock lock(g_lock);
        return g_buffer.Released(key, frames);
    }

    float HeldFor(Key key)
    {
        const double     now = Now();
        std::scoped_lock lock(g_lock);
        return g_buffer.HeldFor(key, now);
    }

    bool Tapped(Key key, float maxHold)
    {
        std::scoped_lock lock(g_lock);
        return g_buffer.Tapped(key, maxHold);
    }

    bool LastPress(Key& key, std::uint64_t& frame)
    {
        std::scoped_lock lock(g_lock);
        return g_buffer.LastPress(key, frame);
    }

    Axis2 Stick(bool right, std::uint32_t framesAgo)
    {
        std::scoped_lock lock(g_lock);
        return g_buffer.Stick(right, framesAgo);
    }

    Axis2 Mouse(std::uint32_t framesAgo)
    {
        std::scoped_lock lock(g_lock);
        return g_buffer.Mouse(framesAgo);
    }

    std::uint32_t InputContext()
    {
        if (g_seenDispatch.load(std::memory_order_acquire)) return g_context.load(std::memory_order_relaxed);
        std::uint32_t context  = kNoContext;
        bool          gameplay = false;
        ReadContext(context, gameplay);
        return context;
    }

    bool GameplayOwnsInput()
    {
        if (g_seenDispatch.load(std::memory_order_acquire)) return g_gameplay.load(std::memory_order_relaxed);
        std::uint32_t context  = kNoContext;
        bool          gameplay = false;
        ReadContext(context, gameplay);
        return gameplay;
    }

    TakeoverId TakeOver(Key key, float holdSeconds)
    {
        if (!Hooked()) return 0;
        std::scoped_lock lock(g_lock);
        Slot& s         = g_slots.emplace_back();
        s.machine.key   = key;
        s.machine.hold  = holdSeconds;
        s.live          = true;
        return static_cast<TakeoverId>(g_slots.size());
    }

    void Release(TakeoverId id)
    {
        std::scoped_lock lock(g_lock);
        if (id == 0 || id > g_slots.size()) return;
        g_slots[id - 1].live = false;
    }

}  // namespace masher
