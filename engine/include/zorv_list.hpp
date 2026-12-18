#pragma once

#include "types.hpp"

#include <cstddef>
#include <cstdint>
#include <deque>
#include <optional>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace crdt {

struct ListOp {
    enum class Kind : uint8_t {
        Insert = 0,
        Delete = 1,
    };

    Kind kind = Kind::Insert;
    ItemId id{};
    std::optional<ItemId> left_origin;
    std::optional<ItemId> right_origin;
    std::string value;

    bool operator==(const ListOp&) const = default;
};

class ZorvList {
public:
    explicit ZorvList(uint64_t client_id = 1) : client_id_(client_id) {}

    ListOp insert(size_t index, std::string_view value) {
        size_t active = size();
        if (index > active) {
            index = active;
        }
        std::optional<ItemId> left_origin;
        std::optional<ItemId> right_origin;
        size_t seen = 0;
        for (const Node* n : order_) {
            if (n->deleted) {
                continue;
            }
            if (seen + 1 == index) {
                left_origin = n->id;
            }
            if (seen == index) {
                right_origin = n->id;
                break;
            }
            ++seen;
        }

        ListOp op;
        op.kind = ListOp::Kind::Insert;
        op.id = ItemId{client_id_, next_clock_++};
        op.left_origin = left_origin;
        op.right_origin = right_origin;
        op.value = std::string(value);
        integrate(op);
        return op;
    }

    std::optional<ListOp> erase(size_t index) {
        size_t seen = 0;
        for (Node* n : order_) {
            if (n->deleted) {
                continue;
            }
            if (seen == index) {
                n->deleted = true;
                ListOp op;
                op.kind = ListOp::Kind::Delete;
                op.id = n->id;
                return op;
            }
            ++seen;
        }
        return std::nullopt;
    }

    bool integrate(const ListOp& op) {
        if (op.kind == ListOp::Kind::Delete) {
            auto it = by_id_.find(id_key(op.id));
            if (it == by_id_.end()) {
                return false;
            }
            if (it->second->deleted) {
                return false;
            }
            it->second->deleted = true;
            return true;
        }

        if (by_id_.find(id_key(op.id)) != by_id_.end()) {
            return false;
        }
        if (op.left_origin.has_value() && by_id_.find(id_key(*op.left_origin)) == by_id_.end()) {
            return false;
        }
        if (op.right_origin.has_value() && by_id_.find(id_key(*op.right_origin)) == by_id_.end()) {
            return false;
        }

        if (op.id.client_id == client_id_ && op.id.clock >= next_clock_) {
            next_clock_ = op.id.clock + 1;
        }

        size_t left_idx = 0;
        if (op.left_origin.has_value()) {
            left_idx = index_of_ptr(by_id_.at(id_key(*op.left_origin))) + 1;
        }
        size_t right_idx = order_.size();
        if (op.right_origin.has_value()) {
            right_idx = index_of_ptr(by_id_.at(id_key(*op.right_origin)));
        }

        size_t insert_pos = left_idx;
        for (size_t i = left_idx; i < right_idx; ++i) {
            const Node* o = order_[i];
            size_t o_left = o->left_origin.has_value() ? index_of_ptr(by_id_.at(id_key(*o->left_origin))) + 1 : 0;
            size_t o_right = o->right_origin.has_value() ? index_of_ptr(by_id_.at(id_key(*o->right_origin))) : order_.size();

            if (o_left < left_idx) {
                break;
            }
            if (o_left > left_idx) {
                insert_pos = i + 1;
                continue;
            }
            if (o_left == left_idx) {
                if (o->id.client_id < op.id.client_id) {
                    insert_pos = i + 1;
                    continue;
                }
                if (o->id.client_id > op.id.client_id) {
                    break;
                }
                if (o_right == right_idx && o->id.clock < op.id.clock) {
                    insert_pos = i + 1;
                    continue;
                }
                break;
            }
        }

        pool_.push_back(Node{op.id, op.left_origin, op.right_origin, op.value, false});
        Node* node_ptr = &pool_.back();
        by_id_.emplace(id_key(op.id), node_ptr);
        order_.insert(order_.begin() + static_cast<std::ptrdiff_t>(insert_pos), node_ptr);
        return true;
    }

    size_t size() const {
        size_t count = 0;
        for (const Node* n : order_) {
            if (!n->deleted) {
                ++count;
            }
        }
        return count;
    }

    std::optional<std::string> get(size_t index) const {
        size_t seen = 0;
        for (const Node* n : order_) {
            if (n->deleted) {
                continue;
            }
            if (seen == index) {
                return n->value;
            }
            ++seen;
        }
        return std::nullopt;
    }

    std::vector<std::string> items() const {
        std::vector<std::string> out;
        for (const Node* n : order_) {
            if (!n->deleted) {
                out.push_back(n->value);
            }
        }
        return out;
    }

    std::vector<ListOp> all_ops() const {
        std::vector<ListOp> out;
        out.reserve(order_.size() * 2);
        for (const Node* n : order_) {
            out.push_back(ListOp{
                ListOp::Kind::Insert,
                n->id,
                n->left_origin,
                n->right_origin,
                n->value,
            });
        }
        for (const Node* n : order_) {
            if (n->deleted) {
                out.push_back(ListOp{
                    ListOp::Kind::Delete,
                    n->id,
                    std::nullopt,
                    std::nullopt,
                    std::string{},
                });
            }
        }
        return out;
    }

private:
    struct Node {
        ItemId id{};
        std::optional<ItemId> left_origin;
        std::optional<ItemId> right_origin;
        std::string value;
        bool deleted = false;
    };

    static uint64_t id_key(ItemId id) {
        return (id.client_id * 11400714819323198485ULL) ^ static_cast<uint64_t>(id.clock);
    }

    size_t index_of_ptr(const Node* target) const {
        for (size_t i = 0; i < order_.size(); ++i) {
            if (order_[i] == target) {
                return i;
            }
        }
        return order_.size();
    }

    uint64_t client_id_ = 1;
    uint32_t next_clock_ = 0;
    std::deque<Node> pool_;
    std::vector<Node*> order_;
    std::unordered_map<uint64_t, Node*> by_id_;
};

}
