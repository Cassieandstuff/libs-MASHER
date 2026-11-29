#include <masher/Abi.h>
#include <masher/Masher.h>

#include "core/Buffer.h"
#include "core/Relink.h"
#include "core/Rendezvous.h"
#include "core/Takeover.h"

#include <cmath>
#include <cstddef>
#include <cstdio>
#include <string>
#include <vector>

/// @file
/// @brief The game-free core: the buffer, the takeover machine, the list hand-off and the rendezvous.

namespace {

    int g_failed = 0;
    int g_passed = 0;

    void Check(bool ok, const char* what, int line)
    {
        if (ok) {
            ++g_passed;
            return;
        }
        ++g_failed;
        std::printf("FAIL line %d: %s\n", line, what);
    }

#define CHECK(x) Check((x), #x, __LINE__)

    using masher::Axis2;
    using masher::Device;
    using masher::Key;
    using masher::core::Buffer;
    using masher::core::Raw;

    Raw Down(Key k) { return { Raw::Kind::Button, k.device, k.code, true, false }; }
    Raw Up(Key k) { return { Raw::Kind::Button, k.device, k.code, false, true }; }
    Raw Repeat(Key k) { return { Raw::Kind::Button, k.device, k.code, false, false }; }
    Raw StickAt(bool right, float x, float y)
    {
        Raw r;
        r.kind   = Raw::Kind::Stick;
        r.device = Device::Gamepad;
        r.right  = right;
        r.x      = x;
        r.y      = y;
        return r;
    }
    Raw MouseBy(float x, float y)
    {
        Raw r;
        r.kind   = Raw::Kind::MouseMove;
        r.device = Device::Mouse;
        r.x      = x;
        r.y      = y;
        return r;
    }

    void Frame(Buffer& b, std::vector<Raw> events, double now) { b.Record(events.data(), events.size(), now); }

    bool Near(float a, float b) { return std::fabs(a - b) < 1e-4f; }

    void BufferKeys()
    {
        const Key space{ Device::Keyboard, 0x39 };
        const Key other{ Device::Gamepad, 0x39 };   ///< same code, another device: another key
        Buffer    b;
        CHECK(b.Frame() == 0);
        CHECK(!b.IsDown(space));
        Key           last;
        std::uint64_t lastFrame = 7;
        CHECK(!b.LastPress(last, lastFrame) && lastFrame == 0);

        Frame(b, { Down(space) }, 10.0);
        CHECK(b.Frame() == 1);
        CHECK(b.IsDown(space) && !b.IsDown(other));
        CHECK(b.Pressed(space) && !b.Released(space));
        CHECK(Near(b.HeldFor(space, 10.5), 0.5f));
        CHECK(b.LastPress(last, lastFrame) && last.device == Device::Keyboard && last.code == 0x39 && lastFrame == 1);

        Frame(b, { Repeat(space) }, 10.1);
        CHECK(b.IsDown(space));
        CHECK(!b.Pressed(space) && b.Pressed(space, 2));
        CHECK(!b.Pressed(space, 0));

        Frame(b, { Up(space) }, 10.15);
        CHECK(!b.IsDown(space) && b.Released(space));
        CHECK(Near(b.HeldFor(space, 11.0), 0.0f));
        CHECK(b.Tapped(space, 0.2f) && !b.Tapped(space, 0.1f));

        Frame(b, {}, 10.2);
        CHECK(!b.Released(space) && b.Released(space, 2));
        CHECK(!b.Tapped(space, 0.2f));

        /// @note A release never seen pressed changes nothing; nor does a second press edge while down.
        Frame(b, { Up(other) }, 10.3);
        CHECK(!b.Released(other));
        Frame(b, { Down(other) }, 10.4);
        Frame(b, { Down(other) }, 10.9);
        CHECK(Near(b.HeldFor(other, 11.4), 1.0f));
    }

    void BufferAxes()
    {
        Buffer b;
        CHECK(Near(b.Stick(false, 0).x, 0.0f));
        Frame(b, { StickAt(false, 0.5f, -0.5f), MouseBy(3, 4), MouseBy(1, -1) }, 1.0);
        CHECK(Near(b.Stick(false, 0).x, 0.5f) && Near(b.Stick(false, 0).y, -0.5f));
        CHECK(Near(b.Mouse(0).x, 4.0f) && Near(b.Mouse(0).y, 3.0f));
        /// @note Sticks report only on change: a frame without one holds the last; the mouse does not.
        Frame(b, { StickAt(true, 1.0f, 0.0f) }, 1.1);
        CHECK(Near(b.Stick(false, 0).x, 0.5f) && Near(b.Stick(true, 0).x, 1.0f));
        CHECK(Near(b.Mouse(0).x, 0.0f) && Near(b.Mouse(1).x, 4.0f));
        CHECK(Near(b.Stick(true, 1).x, 0.0f));
        CHECK(Near(b.Stick(false, 2).x, 0.0f));   ///< before the first frame
        for (int i = 0; i < 40; ++i) Frame(b, {}, 2.0 + i);
        CHECK(Near(b.Stick(false, masher::kHistory).x, 0.0f));   ///< past the history
        CHECK(Near(b.Stick(false, masher::kHistory - 1).x, 0.5f));
    }

    void Takeover()
    {
        using masher::core::Step;
        using masher::core::Takeover;
        using masher::core::Verdict;
        const Key fav{ Device::Gamepad, 0x1000 };

        Takeover t;
        t.key  = fav;
        t.hold = 0.25f;

        // A quick tap in gameplay: hidden, then replayed on release.
        CHECK(Step(t, true, false, 1.0, true, false) == Verdict::Claim);
        CHECK(Step(t, false, false, 1.1, true, false) == Verdict::Claim);
        CHECK(Step(t, false, true, 1.2, true, false) == Verdict::ClaimReplay);
        CHECK(t.pendingUp && t.phase == Takeover::Phase::Idle);
        t.pendingUp = false;

        // A hold: the taker's alone.
        CHECK(Step(t, true, false, 2.0, true, false) == Verdict::Claim);
        CHECK(Step(t, false, true, 2.3, true, false) == Verdict::Claim);
        CHECK(!t.pendingUp);

        // A press in a menu passes, to its release, even if gameplay owns input by then.
        CHECK(Step(t, true, false, 3.0, false, false) == Verdict::Pass);
        CHECK(Step(t, false, false, 3.1, true, false) == Verdict::Pass);
        CHECK(Step(t, false, true, 3.2, true, false) == Verdict::Pass);

        // Taken in gameplay, still hidden when a menu opens mid-press; the release replays.
        CHECK(Step(t, true, false, 4.0, true, false) == Verdict::Claim);
        CHECK(Step(t, false, true, 4.1, false, false) == Verdict::ClaimReplay);
        t.pendingUp = false;

        // A press while an overlay takes input is not taken; a release under one replays nothing.
        CHECK(Step(t, true, false, 5.0, true, true) == Verdict::Pass);
        CHECK(Step(t, false, true, 5.1, true, false) == Verdict::Pass);
        CHECK(Step(t, true, false, 6.0, true, false) == Verdict::Claim);
        CHECK(Step(t, false, true, 6.1, true, true) == Verdict::Claim);
        CHECK(!t.pendingUp);

        // A release never seen pressed passes.
        CHECK(Step(t, false, true, 7.0, true, false) == Verdict::Pass);
    }

    struct Node {
        int   id;
        Node* next = nullptr;
    };

    std::vector<int> Walk(const Node* n)
    {
        std::vector<int> ids;
        for (; n; n = n->next) ids.push_back(n->id);
        return ids;
    }

    void Relink()
    {
        Node a{ 1 }, b{ 2 }, c{ 3 }, d{ 4 };
        a.next = &b;
        b.next = &c;
        c.next = &d;
        Node x{ 10 }, y{ 11 };
        Node* extra[] = { &x, &y };
        masher::core::Relink<Node> r;

        // Hide the middle two and add two.
        Node* head = r.Build(&a, [](const Node* n) { return n->id == 2 || n->id == 3; }, extra, 2);
        CHECK((Walk(head) == std::vector<int>{ 1, 4, 10, 11 }));
        r.Restore();
        CHECK((Walk(&a) == std::vector<int>{ 1, 2, 3, 4 }));

        // Hide the head and the tail, add nothing.
        head = r.Build(&a, [](const Node* n) { return n->id == 1 || n->id == 4; }, nullptr, 0);
        CHECK((Walk(head) == std::vector<int>{ 2, 3 }));
        r.Restore();
        CHECK((Walk(&a) == std::vector<int>{ 1, 2, 3, 4 }));

        // Hide everything; then only extras; then an empty list with extras.
        head = r.Build(&a, [](const Node*) { return true; }, nullptr, 0);
        CHECK(head == nullptr);
        r.Restore();
        head = r.Build(&a, [](const Node*) { return true; }, extra, 1);
        CHECK((Walk(head) == std::vector<int>{ 10 }));
        r.Restore();
        CHECK((Walk(&a) == std::vector<int>{ 1, 2, 3, 4 }));
        head = r.Build(nullptr, [](const Node*) { return false; }, extra, 2);
        CHECK((Walk(head) == std::vector<int>{ 10, 11 }));
        r.Restore();
        CHECK(a.next == &b && b.next == &c && c.next == &d && d.next == nullptr);
    }

    void Rendezvous()
    {
        const std::wstring name = std::wstring(masher::core::Process()) + L".test";
        int                first = 0, second = 0;
        CHECK(masher::core::Claim(name.c_str(), &first) == &first);
        CHECK(masher::core::Claim(name.c_str(), &second) == &first);
        CHECK(std::wstring(masher::core::Process()).starts_with(L"Local\\MASHER.Host."));
    }

    void Abi()
    {
        CHECK(masher::abi::Compatible(masher::abi::kMajor));
        CHECK(!masher::abi::Compatible(masher::abi::kMajor + 1));
        masher::abi::Host   h;
        masher::abi::Client c;
        CHECK(h.size == sizeof(h) && h.major == masher::abi::kMajor);
        CHECK(c.size == sizeof(c) && c.major == masher::abi::kMajor);
        CHECK(offsetof(masher::abi::Host, major) == 4 && offsetof(masher::abi::Client, minor) == 8);
    }

}  // namespace

int main()
{
    BufferKeys();
    BufferAxes();
    Takeover();
    Relink();
    Rendezvous();
    Abi();
    std::printf("masher-test: %d passed, %d failed\n", g_passed, g_failed);
    return g_failed == 0 ? 0 : 1;
}
