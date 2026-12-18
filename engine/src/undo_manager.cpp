#include "undo_manager.hpp"

#include <algorithm>
#include <utility>

namespace crdt {

UndoManager::UndoManager(YataDoc& doc) : doc_(doc) {}

Operation UndoManager::local_insert(size_t index, std::string_view text) {
    Operation op = doc_.local_insert(index, text);
    if (!op.text.empty()) {
        UndoGroup group;
        group.segments.push_back(UndoSegment{
            true,
            op.id,
            static_cast<uint32_t>(op.text.size()),
            op.text,
        });
        undo_stack_.push_back(std::move(group));
        redo_stack_.clear();
    }
    return op;
}

std::vector<Operation> UndoManager::local_delete(size_t index, size_t len) {
    if (len == 0) {
        return {};
    }
    std::string full_text = doc_.get_text();
    if (index >= full_text.size()) {
        return {};
    }
    size_t actual_len = std::min(len, full_text.size() - index);
    std::string deleted_slice = full_text.substr(index, actual_len);

    std::vector<Operation> dels = doc_.local_delete(index, actual_len);
    if (!dels.empty()) {
        UndoGroup group;
        size_t offset = 0;
        for (const auto& d : dels) {
            size_t seg_len = static_cast<size_t>(d.delete_len);
            std::string seg_text = (offset + seg_len <= deleted_slice.size())
                ? deleted_slice.substr(offset, seg_len)
                : std::string{};
            offset += seg_len;
            group.segments.push_back(UndoSegment{
                false,
                d.id,
                d.delete_len,
                std::move(seg_text),
            });
        }
        undo_stack_.push_back(std::move(group));
        redo_stack_.clear();
    }
    return dels;
}

std::vector<Operation> UndoManager::apply_group(
    const UndoGroup& group,
    std::vector<UndoGroup>& opposite_stack
) {
    std::vector<Operation> out;
    UndoGroup opposite;

    for (auto it = group.segments.rbegin(); it != group.segments.rend(); ++it) {
        const UndoSegment& seg = *it;
        if (seg.was_insert) {
            std::vector<std::pair<ItemId, std::string>> deleted_segs;
            auto dels = doc_.delete_by_item_range(seg.id, seg.len, &deleted_segs);
            for (auto& d : dels) {
                out.push_back(std::move(d));
            }
            for (const auto& [did, dtext] : deleted_segs) {
                opposite.segments.push_back(UndoSegment{
                    false,
                    did,
                    static_cast<uint32_t>(dtext.size()),
                    dtext,
                });
            }
        } else {
            if (seg.text.empty()) {
                continue;
            }
            size_t idx = doc_.index_of_item(seg.id).value_or(doc_.get_stats().active_chars);
            Operation ins = doc_.local_insert(idx, seg.text);
            if (!ins.text.empty()) {
                opposite.segments.push_back(UndoSegment{
                    true,
                    ins.id,
                    static_cast<uint32_t>(ins.text.size()),
                    ins.text,
                });
                out.push_back(std::move(ins));
            }
        }
    }

    if (!opposite.segments.empty()) {
        opposite_stack.push_back(std::move(opposite));
    }
    return out;
}

std::vector<Operation> UndoManager::undo() {
    if (undo_stack_.empty()) {
        return {};
    }
    UndoGroup group = std::move(undo_stack_.back());
    undo_stack_.pop_back();
    return apply_group(group, redo_stack_);
}

std::vector<Operation> UndoManager::redo() {
    if (redo_stack_.empty()) {
        return {};
    }
    UndoGroup group = std::move(redo_stack_.back());
    redo_stack_.pop_back();
    return apply_group(group, undo_stack_);
}

bool UndoManager::can_undo() const {
    return !undo_stack_.empty();
}

bool UndoManager::can_redo() const {
    return !redo_stack_.empty();
}

void UndoManager::clear() {
    undo_stack_.clear();
    redo_stack_.clear();
}

}
