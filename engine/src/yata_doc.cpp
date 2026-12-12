#include "yata_doc.hpp"

#include <algorithm>
#include <utility>

namespace crdt {

YataDoc::YataDoc(uint64_t client_id) : client_id_(client_id) {
    LeafNode* leaf = allocate_leaf();
    root_ = leaf;
    head_leaf_ = leaf;
}

YataDoc::~YataDoc() = default;

YataDoc::Block* YataDoc::allocate_block(
    ItemId id,
    std::optional<ItemId> left_origin,
    std::optional<ItemId> right_origin,
    std::string text,
    bool is_deleted
) {
    blocks_pool_.push_back(Block{
        id,
        left_origin,
        right_origin,
        std::move(text),
        is_deleted,
        nullptr,
        0,
    });
    return &blocks_pool_.back();
}

YataDoc::LeafNode* YataDoc::allocate_leaf() {
    auto node = std::make_unique<LeafNode>();
    LeafNode* ptr = node.get();
    nodes_pool_.push_back(std::move(node));
    return ptr;
}

YataDoc::InternalNode* YataDoc::allocate_internal() {
    auto node = std::make_unique<InternalNode>();
    InternalNode* ptr = node.get();
    nodes_pool_.push_back(std::move(node));
    return ptr;
}

std::pair<YataDoc::Block*, size_t> YataDoc::find_by_active_index(size_t index) const {
    if (index >= total_active_chars_) {
        return {nullptr, 0};
    }
    const TreeNode* cur = root_;
    size_t remaining = index;
    while (!cur->is_leaf) {
        const auto* internal = static_cast<const InternalNode*>(cur);
        size_t chosen = 0;
        for (size_t i = 0; i < internal->children.size(); ++i) {
            if (remaining < internal->active_chars[i]) {
                chosen = i;
                break;
            }
            remaining -= internal->active_chars[i];
        }
        cur = internal->children[chosen];
    }
    const auto* leaf = static_cast<const LeafNode*>(cur);
    for (Block* b : leaf->blocks) {
        size_t ac = b->active_len();
        if (remaining < ac) {
            return {b, remaining};
        }
        remaining -= ac;
    }
    return {nullptr, 0};
}

std::pair<YataDoc::Block*, size_t> YataDoc::find_block_at(ItemId id) const {
    auto client_it = client_blocks_.find(id.client_id);
    if (client_it == client_blocks_.end()) {
        return {nullptr, 0};
    }
    const auto& map = client_it->second;
    auto it = map.upper_bound(id.clock);
    if (it == map.begin()) {
        return {nullptr, 0};
    }
    --it;
    Block* b = it->second;
    uint32_t offset = id.clock - b->id.clock;
    if (offset >= b->text.size()) {
        return {nullptr, 0};
    }
    return {b, static_cast<size_t>(offset)};
}

bool YataDoc::has_id(ItemId id) const {
    return find_block_at(id).first != nullptr;
}

std::optional<uint32_t> YataDoc::first_missing_clock(uint64_t client_id, uint32_t start, uint32_t end) const {
    auto client_it = client_blocks_.find(client_id);
    if (client_it == client_blocks_.end()) {
        return start;
    }
    const auto& map = client_it->second;
    uint32_t cur = start;
    auto it = map.upper_bound(cur);
    if (it != map.begin()) {
        auto prev = std::prev(it);
        uint32_t prev_end = prev->second->id.clock + static_cast<uint32_t>(prev->second->text.size());
        if (prev_end > cur) {
            cur = prev_end;
        }
    }
    while (cur < end && it != map.end()) {
        if (it->first > cur) {
            return cur;
        }
        uint32_t blk_end = it->second->id.clock + static_cast<uint32_t>(it->second->text.size());
        if (blk_end > cur) {
            cur = blk_end;
        }
        ++it;
    }
    if (cur < end) {
        return cur;
    }
    return std::nullopt;
}

size_t YataDoc::block_pos(const Block* b) const {
    size_t pos = b->leaf_idx;
    const TreeNode* cur = b->leaf;
    while (cur->parent != nullptr) {
        const InternalNode* parent = cur->parent;
        for (size_t i = 0; i < parent->children.size(); ++i) {
            if (parent->children[i] == cur) {
                break;
            }
            pos += parent->block_counts[i];
        }
        cur = parent;
    }
    return pos;
}

YataDoc::Block* YataDoc::first_block() const {
    LeafNode* leaf = head_leaf_;
    while (leaf != nullptr) {
        if (!leaf->blocks.empty()) {
            return leaf->blocks.front();
        }
        leaf = leaf->next;
    }
    return nullptr;
}

YataDoc::Block* YataDoc::next_block(const Block* b) const {
    if (b == nullptr) {
        return nullptr;
    }
    const LeafNode* leaf = b->leaf;
    if (b->leaf_idx + 1 < leaf->blocks.size()) {
        return leaf->blocks[b->leaf_idx + 1];
    }
    LeafNode* next_leaf = leaf->next;
    while (next_leaf != nullptr) {
        if (!next_leaf->blocks.empty()) {
            return next_leaf->blocks.front();
        }
        next_leaf = next_leaf->next;
    }
    return nullptr;
}

void YataDoc::add_tree_delta(TreeNode* node, int64_t block_delta, int64_t active_delta) {
    if (node->is_leaf) {
        auto* leaf = static_cast<LeafNode*>(node);
        leaf->active_chars = static_cast<size_t>(static_cast<int64_t>(leaf->active_chars) + active_delta);
    }
    TreeNode* cur = node;
    while (cur->parent != nullptr) {
        InternalNode* parent = cur->parent;
        for (size_t i = 0; i < parent->children.size(); ++i) {
            if (parent->children[i] == cur) {
                parent->block_counts[i] = static_cast<size_t>(static_cast<int64_t>(parent->block_counts[i]) + block_delta);
                parent->active_chars[i] = static_cast<size_t>(static_cast<int64_t>(parent->active_chars[i]) + active_delta);
                break;
            }
        }
        cur = parent;
    }
}

void YataDoc::insert_into_parent(
    TreeNode* left_child,
    TreeNode* right_child,
    size_t right_blocks,
    size_t right_active
) {
    InternalNode* parent = left_child->parent;
    if (parent == nullptr) {
        InternalNode* new_root = allocate_internal();
        size_t left_blocks = 0;
        size_t left_active = 0;
        if (left_child->is_leaf) {
            auto* lf = static_cast<LeafNode*>(left_child);
            left_blocks = lf->blocks.size();
            left_active = lf->active_chars;
        } else {
            auto* in = static_cast<InternalNode*>(left_child);
            for (size_t c : in->block_counts) {
                left_blocks += c;
            }
            for (size_t a : in->active_chars) {
                left_active += a;
            }
        }
        new_root->children = {left_child, right_child};
        new_root->block_counts = {left_blocks, right_blocks};
        new_root->active_chars = {left_active, right_active};
        left_child->parent = new_root;
        right_child->parent = new_root;
        root_ = new_root;
        return;
    }

    size_t idx = 0;
    while (idx < parent->children.size() && parent->children[idx] != left_child) {
        ++idx;
    }
    parent->block_counts[idx] -= right_blocks;
    parent->active_chars[idx] -= right_active;
    parent->children.insert(parent->children.begin() + static_cast<std::ptrdiff_t>(idx + 1), right_child);
    parent->block_counts.insert(parent->block_counts.begin() + static_cast<std::ptrdiff_t>(idx + 1), right_blocks);
    parent->active_chars.insert(parent->active_chars.begin() + static_cast<std::ptrdiff_t>(idx + 1), right_active);
    right_child->parent = parent;

    if (parent->children.size() > kMaxChildren) {
        size_t mid = parent->children.size() / 2;
        InternalNode* right_internal = allocate_internal();
        right_internal->children.assign(
            parent->children.begin() + static_cast<std::ptrdiff_t>(mid),
            parent->children.end()
        );
        right_internal->block_counts.assign(
            parent->block_counts.begin() + static_cast<std::ptrdiff_t>(mid),
            parent->block_counts.end()
        );
        right_internal->active_chars.assign(
            parent->active_chars.begin() + static_cast<std::ptrdiff_t>(mid),
            parent->active_chars.end()
        );
        parent->children.resize(mid);
        parent->block_counts.resize(mid);
        parent->active_chars.resize(mid);

        size_t moved_blocks = 0;
        size_t moved_active = 0;
        for (size_t i = 0; i < right_internal->children.size(); ++i) {
            right_internal->children[i]->parent = right_internal;
            moved_blocks += right_internal->block_counts[i];
            moved_active += right_internal->active_chars[i];
        }
        insert_into_parent(parent, right_internal, moved_blocks, moved_active);
    }
}

void YataDoc::insert_block_after(Block* prev, Block* new_blk) {
    LeafNode* target_leaf = nullptr;
    size_t insert_idx = 0;
    if (prev == nullptr) {
        target_leaf = head_leaf_;
        insert_idx = 0;
    } else {
        target_leaf = prev->leaf;
        insert_idx = prev->leaf_idx + 1;
    }

    target_leaf->blocks.insert(
        target_leaf->blocks.begin() + static_cast<std::ptrdiff_t>(insert_idx),
        new_blk
    );
    new_blk->leaf = target_leaf;
    for (size_t i = insert_idx; i < target_leaf->blocks.size(); ++i) {
        target_leaf->blocks[i]->leaf_idx = i;
    }

    ++total_blocks_;
    add_tree_delta(target_leaf, 1, static_cast<int64_t>(new_blk->active_len()));

    if (target_leaf->blocks.size() > kMaxLeafEntries) {
        size_t mid = target_leaf->blocks.size() / 2;
        LeafNode* right_leaf = allocate_leaf();
        right_leaf->blocks.assign(
            target_leaf->blocks.begin() + static_cast<std::ptrdiff_t>(mid),
            target_leaf->blocks.end()
        );
        target_leaf->blocks.resize(mid);

        right_leaf->prev = target_leaf;
        right_leaf->next = target_leaf->next;
        if (target_leaf->next != nullptr) {
            target_leaf->next->prev = right_leaf;
        }
        target_leaf->next = right_leaf;

        size_t right_active = 0;
        for (size_t i = 0; i < right_leaf->blocks.size(); ++i) {
            Block* blk = right_leaf->blocks[i];
            blk->leaf = right_leaf;
            blk->leaf_idx = i;
            right_active += blk->active_len();
        }
        right_leaf->active_chars = right_active;
        target_leaf->active_chars -= right_active;

        insert_into_parent(target_leaf, right_leaf, right_leaf->blocks.size(), right_active);
    }
}

YataDoc::Block* YataDoc::split_block(Block* b, size_t offset) {
    ItemId right_id{b->id.client_id, b->id.clock + static_cast<uint32_t>(offset)};
    ItemId right_left_origin{b->id.client_id, b->id.clock + static_cast<uint32_t>(offset - 1)};
    std::string right_text = b->text.substr(offset);
    b->text.resize(offset);

    Block* right_blk = allocate_block(
        right_id,
        right_left_origin,
        b->right_origin,
        std::move(right_text),
        b->is_deleted
    );
    client_blocks_[right_id.client_id].emplace(right_id.clock, right_blk);

    size_t moved_active = right_blk->active_len();
    add_tree_delta(b->leaf, 0, -static_cast<int64_t>(moved_active));
    insert_block_after(b, right_blk);
    return right_blk;
}

void YataDoc::mark_block_deleted(Block* b) {
    if (b->is_deleted) {
        return;
    }
    size_t len = b->text.size();
    b->is_deleted = true;
    total_active_chars_ -= len;
    total_tombstone_chars_ += len;
    add_tree_delta(b->leaf, 0, -static_cast<int64_t>(len));
}

void YataDoc::advance_state_vector(uint64_t client_id) {
    auto client_it = client_blocks_.find(client_id);
    if (client_it == client_blocks_.end()) {
        return;
    }
    const auto& map = client_it->second;
    uint32_t expected = state_vector_.next_clock(client_id);
    auto it = map.upper_bound(expected);
    if (it != map.begin()) {
        auto prev = std::prev(it);
        uint32_t prev_end = prev->second->id.clock + static_cast<uint32_t>(prev->second->text.size());
        if (prev_end > expected) {
            state_vector_.update(client_id, prev_end - 1);
            expected = prev_end;
        }
    }
    while (it != map.end() && it->first == expected) {
        uint32_t end_clock = it->second->id.clock + static_cast<uint32_t>(it->second->text.size());
        state_vector_.update(client_id, end_clock - 1);
        expected = end_clock;
        ++it;
    }
}

Operation YataDoc::local_insert(size_t index, std::string_view text) {
    Operation op;
    op.kind = Operation::Kind::Insert;
    if (text.empty()) {
        return op;
    }
    if (index > total_active_chars_) {
        index = total_active_chars_;
    }

    Block* left_blk = nullptr;
    Block* right_blk = nullptr;

    if (index == 0) {
        if (total_active_chars_ > 0) {
            auto [blk, off] = find_by_active_index(0);
            if (off > 0) {
                blk = split_block(blk, off);
            }
            right_blk = blk;
        }
    } else if (index == total_active_chars_) {
        auto [blk, off] = find_by_active_index(index - 1);
        if (off + 1 < blk->text.size()) {
            split_block(blk, off + 1);
        }
        left_blk = blk;
    } else {
        auto [blk, off] = find_by_active_index(index);
        if (off > 0) {
            Block* right_half = split_block(blk, off);
            left_blk = blk;
            right_blk = right_half;
        } else {
            right_blk = blk;
            auto [lblk, loff] = find_by_active_index(index - 1);
            if (loff + 1 < lblk->text.size()) {
                split_block(lblk, loff + 1);
            }
            left_blk = lblk;
        }
    }

    ItemId op_id{client_id_, next_local_clock_};
    next_local_clock_ += static_cast<uint32_t>(text.size());

    std::optional<ItemId> left_origin;
    if (left_blk != nullptr) {
        left_origin = left_blk->end_id();
    }
    std::optional<ItemId> right_origin;
    if (right_blk != nullptr) {
        right_origin = right_blk->id;
    }

    op.id = op_id;
    op.left_origin = left_origin;
    op.right_origin = right_origin;
    op.text.assign(text);

    bool can_coalesce = false;
    if (left_blk != nullptr &&
        left_blk->id.client_id == client_id_ &&
        !left_blk->is_deleted &&
        left_blk->id.clock + left_blk->text.size() == op_id.clock) {
        Block* adj = next_block(left_blk);
        if (adj == right_blk) {
            if (!left_blk->right_origin.has_value() && !right_origin.has_value()) {
                can_coalesce = true;
            } else if (left_blk->right_origin.has_value() && right_origin.has_value() &&
                       *left_blk->right_origin == *right_origin) {
                can_coalesce = true;
            }
        }
    }

    if (can_coalesce) {
        left_blk->text.append(text);
        total_active_chars_ += text.size();
        add_tree_delta(left_blk->leaf, 0, static_cast<int64_t>(text.size()));
    } else {
        Block* new_blk = allocate_block(op_id, left_origin, right_origin, op.text, false);
        client_blocks_[client_id_].emplace(op_id.clock, new_blk);
        Block* prev_for_tree = left_blk;
        if (prev_for_tree == nullptr && right_blk != nullptr) {
            Block* first = first_block();
            if (first != right_blk) {
                Block* cur = first;
                while (cur != nullptr && next_block(cur) != right_blk) {
                    cur = next_block(cur);
                }
                prev_for_tree = cur;
            }
        } else if (left_blk == nullptr && right_blk == nullptr) {
            Block* cur = first_block();
            while (cur != nullptr && next_block(cur) != nullptr) {
                cur = next_block(cur);
            }
            prev_for_tree = cur;
        }
        insert_block_after(prev_for_tree, new_blk);
        total_active_chars_ += text.size();
    }

    advance_state_vector(client_id_);
    return op;
}

std::vector<Operation> YataDoc::local_delete(size_t index, size_t len) {
    std::vector<Operation> ops;
    if (len == 0 || index >= total_active_chars_) {
        return ops;
    }
    if (index + len > total_active_chars_) {
        len = total_active_chars_ - index;
    }

    auto [cur_blk, cur_off] = find_by_active_index(index);
    if (cur_off > 0) {
        cur_blk = split_block(cur_blk, cur_off);
    }

    size_t remaining = len;
    while (remaining > 0 && cur_blk != nullptr) {
        Block* nxt = next_block(cur_blk);
        if (cur_blk->is_deleted) {
            cur_blk = nxt;
            continue;
        }
        if (cur_blk->text.size() > remaining) {
            nxt = split_block(cur_blk, remaining);
        }
        size_t del_len = cur_blk->text.size();
        Operation op;
        op.kind = Operation::Kind::Delete;
        op.id = cur_blk->id;
        op.delete_len = static_cast<uint32_t>(del_len);
        if (!ops.empty() &&
            ops.back().id.client_id == op.id.client_id &&
            ops.back().id.clock + ops.back().delete_len == op.id.clock) {
            ops.back().delete_len += op.delete_len;
        } else {
            ops.push_back(std::move(op));
        }
        mark_block_deleted(cur_blk);
        remaining -= del_len;
        cur_blk = nxt;
    }
    return ops;
}

void YataDoc::queue_pending(ItemId missing_dep, Operation op) {
    pending_by_dep_[missing_dep.client_id][missing_dep.clock].push_back(std::move(op));
    ++pending_count_;
}

void YataDoc::drain_ready_pending(
    uint64_t client_id,
    uint32_t start,
    uint32_t end,
    std::deque<Operation>& worklist
) {
    auto client_it = pending_by_dep_.find(client_id);
    if (client_it == pending_by_dep_.end()) {
        return;
    }
    auto& clock_map = client_it->second;
    auto it = clock_map.lower_bound(start);
    while (it != clock_map.end() && it->first < end) {
        for (auto& op : it->second) {
            worklist.push_back(std::move(op));
            --pending_count_;
        }
        it = clock_map.erase(it);
    }
    if (clock_map.empty()) {
        pending_by_dep_.erase(client_it);
    }
}

bool YataDoc::integrate_insert(
    const Operation& op,
    std::vector<std::pair<uint64_t, std::pair<uint32_t, uint32_t>>>& newly_added
) {
    if (op.text.empty()) {
        return false;
    }

    uint32_t start_clock = op.id.clock;
    uint32_t total_len = static_cast<uint32_t>(op.text.size());
    uint32_t end_clock = start_clock + total_len;
    uint32_t offset = 0;

    while (offset < total_len) {
        ItemId probe{op.id.client_id, start_clock + offset};
        auto [existing_blk, existing_off] = find_block_at(probe);
        if (existing_blk == nullptr) {
            break;
        }
        size_t avail = existing_blk->text.size() - existing_off;
        size_t rem = total_len - offset;
        offset += static_cast<uint32_t>(std::min(avail, rem));
    }

    if (offset >= total_len) {
        return false;
    }

    Operation effective = op;
    if (offset > 0) {
        effective.id.clock = start_clock + offset;
        effective.left_origin = ItemId{op.id.client_id, effective.id.clock - 1};
        effective.text = op.text.substr(offset);
    }

    if (effective.id.client_id == client_id_) {
        uint32_t req_next = effective.id.clock + static_cast<uint32_t>(effective.text.size());
        if (req_next > next_local_clock_) {
            next_local_clock_ = req_next;
        }
    }

    if (effective.left_origin.has_value() && !has_id(*effective.left_origin)) {
        queue_pending(*effective.left_origin, std::move(effective));
        return false;
    }
    if (effective.right_origin.has_value() && !has_id(*effective.right_origin)) {
        queue_pending(*effective.right_origin, std::move(effective));
        return false;
    }

    if (auto missing = first_missing_clock(
            effective.id.client_id,
            effective.id.clock,
            effective.id.clock + static_cast<uint32_t>(effective.text.size())
        ); !missing.has_value()) {
        return false;
    }

    Block* left_blk = nullptr;
    if (effective.left_origin.has_value()) {
        auto [lblk, loff] = find_block_at(*effective.left_origin);
        if (loff + 1 < lblk->text.size()) {
            split_block(lblk, loff + 1);
        }
        left_blk = lblk;
    }

    Block* right_blk = nullptr;
    if (effective.right_origin.has_value()) {
        auto [rblk, roff] = find_block_at(*effective.right_origin);
        if (roff > 0) {
            rblk = split_block(rblk, roff);
        }
        right_blk = rblk;
    }

    int64_t left_pos = left_blk != nullptr ? static_cast<int64_t>(block_pos(left_blk)) : -1;
    uint32_t left_off = left_blk != nullptr ? static_cast<uint32_t>(left_blk->text.size() - 1) : 0;
    std::pair<int64_t, uint32_t> item_left_key{left_pos, left_off};

    Block* dest_after = left_blk;
    bool scanning = false;
    Block* cur = left_blk != nullptr ? next_block(left_blk) : first_block();

    while (cur != nullptr && cur != right_blk) {
        std::pair<int64_t, uint32_t> o_left_key{-1, 0};
        if (cur->left_origin.has_value()) {
            auto [ol_blk, ol_off] = find_block_at(*cur->left_origin);
            o_left_key = {static_cast<int64_t>(block_pos(ol_blk)), static_cast<uint32_t>(ol_off)};
        }
        if (o_left_key < item_left_key) {
            break;
        }
        if (o_left_key == item_left_key) {
            if (cur->id < effective.id) {
                scanning = false;
            } else {
                scanning = true;
            }
        }
        if (!scanning) {
            dest_after = cur;
        }
        cur = next_block(cur);
    }

    bool can_coalesce = false;
    if (dest_after != nullptr &&
        dest_after->id.client_id == effective.id.client_id &&
        !dest_after->is_deleted &&
        dest_after->id.clock + dest_after->text.size() == effective.id.clock &&
        effective.left_origin.has_value() &&
        *effective.left_origin == dest_after->end_id() &&
        dest_after->right_origin == effective.right_origin) {
        can_coalesce = true;
    }

    if (can_coalesce) {
        dest_after->text.append(effective.text);
        total_active_chars_ += effective.text.size();
        add_tree_delta(dest_after->leaf, 0, static_cast<int64_t>(effective.text.size()));
    } else {
        Block* new_blk = allocate_block(
            effective.id,
            effective.left_origin,
            effective.right_origin,
            effective.text,
            false
        );
        client_blocks_[effective.id.client_id].emplace(effective.id.clock, new_blk);
        insert_block_after(dest_after, new_blk);
        total_active_chars_ += effective.text.size();
    }

    advance_state_vector(effective.id.client_id);
    newly_added.emplace_back(
        effective.id.client_id,
        std::pair<uint32_t, uint32_t>{effective.id.clock, end_clock}
    );
    return true;
}

bool YataDoc::integrate_delete(const Operation& op) {
    if (op.delete_len == 0) {
        return false;
    }
    uint32_t start = op.id.clock;
    uint32_t end = start + op.delete_len;

    if (auto missing = first_missing_clock(op.id.client_id, start, end); missing.has_value()) {
        queue_pending(ItemId{op.id.client_id, *missing}, op);
        return false;
    }

    uint32_t cur = start;
    bool any_newly_deleted = false;
    while (cur < end) {
        auto [blk, off] = find_block_at(ItemId{op.id.client_id, cur});
        if (off > 0) {
            blk = split_block(blk, off);
        }
        uint32_t rem = end - cur;
        if (blk->text.size() > rem) {
            split_block(blk, rem);
        }
        if (!blk->is_deleted) {
            mark_block_deleted(blk);
            any_newly_deleted = true;
        }
        cur += static_cast<uint32_t>(blk->text.size());
    }
    return any_newly_deleted;
}

bool YataDoc::try_integrate_single(
    const Operation& op,
    std::vector<std::pair<uint64_t, std::pair<uint32_t, uint32_t>>>& newly_added
) {
    if (op.kind == Operation::Kind::Insert) {
        return integrate_insert(op, newly_added);
    }
    return integrate_delete(op);
}

bool YataDoc::integrate(const Operation& op) {
    std::deque<Operation> worklist;
    worklist.push_back(op);
    bool root_integrated = false;
    bool first = true;

    while (!worklist.empty()) {
        Operation cur_op = std::move(worklist.front());
        worklist.pop_front();

        std::vector<std::pair<uint64_t, std::pair<uint32_t, uint32_t>>> newly_added;
        bool ok = try_integrate_single(cur_op, newly_added);
        if (first) {
            root_integrated = ok;
            first = false;
        }
        for (const auto& [cid, range] : newly_added) {
            drain_ready_pending(cid, range.first, range.second, worklist);
        }
    }

    return root_integrated;
}

std::string YataDoc::get_text() const {
    std::string result;
    result.reserve(total_active_chars_);
    const LeafNode* leaf = head_leaf_;
    while (leaf != nullptr) {
        for (const Block* b : leaf->blocks) {
            if (!b->is_deleted) {
                result.append(b->text);
            }
        }
        leaf = leaf->next;
    }
    return result;
}

StateVector YataDoc::get_state_vector() const {
    return state_vector_;
}

DocStats YataDoc::get_stats() const {
    return DocStats{
        total_active_chars_,
        total_tombstone_chars_,
        total_blocks_,
        pending_count_,
    };
}

std::vector<Operation> YataDoc::collect_missing_inserts(const StateVector& remote_sv) const {
    std::vector<Operation> inserts;
    for (const auto& [cid, clock_map] : client_blocks_) {
        uint32_t remote_next = remote_sv.next_clock(cid);
        auto it = clock_map.upper_bound(remote_next);
        if (it != clock_map.begin()) {
            auto prev = std::prev(it);
            uint32_t prev_end = prev->second->id.clock + static_cast<uint32_t>(prev->second->text.size());
            if (prev_end > remote_next) {
                it = prev;
            }
        }
        for (; it != clock_map.end(); ++it) {
            const Block* b = it->second;
            uint32_t b_end = b->id.clock + static_cast<uint32_t>(b->text.size());
            if (b_end <= remote_next) {
                continue;
            }
            Operation op;
            op.kind = Operation::Kind::Insert;
            if (b->id.clock < remote_next) {
                uint32_t skip = remote_next - b->id.clock;
                op.id = ItemId{cid, remote_next};
                op.left_origin = ItemId{cid, remote_next - 1};
                op.right_origin = b->right_origin;
                op.text = b->text.substr(skip);
            } else {
                op.id = b->id;
                op.left_origin = b->left_origin;
                op.right_origin = b->right_origin;
                op.text = b->text;
            }
            inserts.push_back(std::move(op));
        }
    }
    return inserts;
}

std::vector<Operation> YataDoc::collect_deletes() const {
    std::vector<Operation> deletes;
    for (const auto& [cid, clock_map] : client_blocks_) {
        for (const auto& [clock, blk] : clock_map) {
            if (!blk->is_deleted) {
                continue;
            }
            uint32_t len = static_cast<uint32_t>(blk->text.size());
            if (!deletes.empty() &&
                deletes.back().id.client_id == cid &&
                deletes.back().id.clock + deletes.back().delete_len == clock) {
                deletes.back().delete_len += len;
            } else {
                Operation op;
                op.kind = Operation::Kind::Delete;
                op.id = ItemId{cid, clock};
                op.delete_len = len;
                deletes.push_back(std::move(op));
            }
        }
    }
    return deletes;
}

}
