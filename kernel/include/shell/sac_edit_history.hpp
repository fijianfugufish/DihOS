#pragma once
#include <stdint.h>

// A view of a NUL-terminated editor buffer. Positions are byte offsets.
struct SacEditBuffer
{
    char *data;
    uint32_t &bytes, &caret, &anchor;
};

// Each replacement is one transaction, including the selection on either side.
// cap excludes the terminator. Even a full-buffer replacement fits the journal.
template<uint32_t cap>
struct SacEditHistory
{
    struct Edit
    {
        uint32_t offset, start, removed, inserted;
        uint32_t before_caret, before_anchor, after_caret, after_anchor;
        uint64_t before_revision, after_revision;
    };
    static constexpr uint32_t history_limit = 128;
    Edit history[history_limit];
    char history_text[2u * cap];
    uint32_t history_count, history_position, history_used;
    uint64_t revision, next_revision;

    void Reset()
    {
        history_count = history_position = history_used = 0;
        revision = next_revision = 0;
    }

    static void ReplaceBytes(SacEditBuffer buffer, uint32_t begin, uint32_t end, const char *text, uint32_t n)
    {
        auto [data, bytes, caret, anchor] = buffer;
        const uint32_t retained = bytes - (end - begin);
        if (begin + n > end)
            for (uint32_t i = bytes; i > end; --i) data[begin + n + i - end - 1u] = data[i - 1u];
        else
            for (uint32_t i = end; i < bytes; ++i) data[begin + n + i - end] = data[i];
        if (n) memcpy(data + begin, text, n);
        bytes = retained + n;
        data[bytes] = 0;
        caret = anchor = begin + n;
    }

    bool Replace(SacEditBuffer buffer, uint32_t begin, uint32_t end, const char *text, uint32_t n)
    {
        auto [data, bytes, caret, anchor] = buffer;
        const uint32_t removed = end - begin;
        if (n > cap - (bytes - removed)) return false;
        if (!removed && !n) return true;

        if (history_position < history_count)
        {
            history_used = history[history_position].offset;
            history_count = history_position;
        }

        const uint32_t needed = removed + n;
        uint32_t discard = history_count == history_limit ? history_limit / 4u : 0u;
        uint32_t freed = discard ? history[discard].offset : 0u;
        while (needed > sizeof(history_text) - (history_used - freed))
        {
            const auto &oldest = history[discard++];
            freed = oldest.offset + oldest.removed + oldest.inserted;
        }
        if (discard)
        {
            history_used -= freed;
            for (uint32_t i = 0; i < history_used; ++i) history_text[i] = history_text[freed + i];
            history_count -= discard;
            for (uint32_t i = 0; i < history_count; ++i)
            {
                history[i] = history[i + discard];
                history[i].offset -= freed;
            }
        }

        auto &edit = history[history_count++];
        edit = {history_used, begin, removed, n, caret, anchor, begin + n, begin + n,
                revision, ++next_revision};
        if (removed) memcpy(history_text + history_used, data + begin, removed);
        if (n) memcpy(history_text + history_used + removed, text, n);
        history_used += needed;
        history_position = history_count;
        ReplaceBytes(buffer, begin, end, text, n);
        revision = edit.after_revision;
        return true;
    }

    void RememberEditSelection(uint32_t caret, uint32_t anchor)
    {
        if (!history_position) return;
        auto &edit = history[history_position - 1u];
        edit.after_caret = caret;
        edit.after_anchor = anchor;
    }

    void ReplayEdit(SacEditBuffer buffer, bool redo)
    {
        auto [data, bytes, caret, anchor] = buffer;
        if (redo ? history_position == history_count : !history_position) return;
        const auto &edit = history[redo ? history_position++ : --history_position];
        if (redo)
        {
            ReplaceBytes(buffer, edit.start, edit.start + edit.removed,
                         history_text + edit.offset + edit.removed, edit.inserted);
            caret = edit.after_caret;
            anchor = edit.after_anchor;
            revision = edit.after_revision;
        }
        else
        {
            ReplaceBytes(buffer, edit.start, edit.start + edit.inserted, history_text + edit.offset, edit.removed);
            caret = edit.before_caret;
            anchor = edit.before_anchor;
            revision = edit.before_revision;
        }
    }
};
