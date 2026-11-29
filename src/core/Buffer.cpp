#include "core/Buffer.h"

namespace masher::core {

    /// @note Buttons are recorded by their edges; the repeats between change nothing.
    void Buffer::Record(const Raw* events, std::size_t count, double now)
    {
        ++m_frame;
        Sample s{};
        for (std::size_t i = 0; i < count; ++i) {
            const Raw& e = events[i];
            switch (e.kind) {
            case Raw::Kind::Button: {
                auto& k = m_keys[Id({ e.device, e.code })];
                if (e.down && !k.down) {
                    k.down         = true;
                    k.downFrame    = m_frame;
                    k.downAt       = now;
                    m_lastKey      = { e.device, e.code };
                    m_lastKeyFrame = m_frame;
                } else if (e.up && k.down) {
                    k.down     = false;
                    k.upFrame  = m_frame;
                    k.lastHold = static_cast<float>(now - k.downAt);
                }
                break;
            }
            case Raw::Kind::Stick:
                (e.right ? m_right : m_left) = { e.x, e.y };
                break;
            case Raw::Kind::MouseMove:
                s.mouse.x += e.x;
                s.mouse.y += e.y;
                break;
            }
        }
        s.left                     = m_left;
        s.right                    = m_right;
        m_ring[m_frame % kHistory] = s;
    }

    const Buffer::KeyState* Buffer::Find(Key k) const
    {
        const auto it = m_keys.find(Id(k));
        return it == m_keys.end() ? nullptr : &it->second;
    }

    bool Buffer::Within(std::uint64_t stamp, std::uint32_t frames) const
    {
        return stamp != 0 && frames != 0 && m_frame - stamp < frames;
    }

    Buffer::Sample Buffer::At(std::uint32_t framesAgo) const
    {
        if (framesAgo >= kHistory || framesAgo >= m_frame) return {};
        return m_ring[(m_frame - framesAgo) % kHistory];
    }

    bool Buffer::IsDown(Key key) const
    {
        const auto* k = Find(key);
        return k && k->down;
    }

    bool Buffer::Pressed(Key key, std::uint32_t frames) const
    {
        const auto* k = Find(key);
        return k && Within(k->downFrame, frames);
    }

    bool Buffer::Released(Key key, std::uint32_t frames) const
    {
        const auto* k = Find(key);
        return k && Within(k->upFrame, frames);
    }

    float Buffer::HeldFor(Key key, double now) const
    {
        const auto* k = Find(key);
        return k && k->down ? static_cast<float>(now - k->downAt) : 0.0f;
    }

    bool Buffer::Tapped(Key key, float maxHold) const
    {
        const auto* k = Find(key);
        return k && Within(k->upFrame, 1) && k->lastHold <= maxHold;
    }

    bool Buffer::LastPress(Key& key, std::uint64_t& frame) const
    {
        key   = m_lastKey;
        frame = m_lastKeyFrame;
        return m_lastKeyFrame != 0;
    }

    Axis2 Buffer::Stick(bool right, std::uint32_t framesAgo) const
    {
        const Sample s = At(framesAgo);
        return right ? s.right : s.left;
    }

    Axis2 Buffer::Mouse(std::uint32_t framesAgo) const
    {
        return At(framesAgo).mouse;
    }

}  // namespace masher::core
