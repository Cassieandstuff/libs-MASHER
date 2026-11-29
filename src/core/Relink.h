#pragma once

#include <cstddef>
#include <cstdint>
#include <vector>

/// @file
/// @brief Builds the event list the game is handed when some events are hidden or added, and puts the device
///        manager's own list back afterwards. A template over any node with a `next` pointer, so it is tested game-free.
/// @note  The device manager's events live in its own queue and are linked through their `next`. The hand-off relinks
///        them for the one call, then restores every `next` it wrote: the queue the engine clears after the dispatch
///        is exactly the one it filled.

namespace masher::core {

    template <class Node>
    class Relink
    {
    public:
        /// @brief Links the nodes of `head` that `hidden` passes over, then `extra[0..extraCount)`.
        /// @return The new head (null when nothing is left).
        template <class Hidden>
        Node* Build(Node* head, Hidden&& hidden, Node* const* extra, std::size_t extraCount)
        {
            m_saved.clear();
            Node* first = nullptr;
            Node* last  = nullptr;
            bool  lastOwn = false;
            const auto append = [&](Node* n, bool own) {
                if (last) {
                    if (lastOwn) m_saved.push_back({ last, last->next });
                    last->next = n;
                } else {
                    first = n;
                }
                last  = n;
                lastOwn = own;
            };
            for (Node* n = head; n; n = n->next) {
                if (!hidden(n)) append(n, true);
            }
            for (std::size_t i = 0; i < extraCount; ++i) append(extra[i], false);
            if (last && last->next) {
                if (lastOwn) m_saved.push_back({ last, last->next });
                last->next = nullptr;
            }
            return first;
        }

        /// @brief Puts back every `next` Build wrote on the device manager's nodes (not the extras).
        void Restore()
        {
            for (auto it = m_saved.rbegin(); it != m_saved.rend(); ++it) it->node->next = it->next;
            m_saved.clear();
        }

    private:
        struct Saved {
            Node* node;
            Node* next;
        };

        std::vector<Saved> m_saved;
    };

}  // namespace masher::core
