#include "binary_codec.hpp"

#include <cstring>
#include <limits>

namespace crdt::codec {

namespace {

bool read_bytes(std::span<const uint8_t>& input, size_t count, std::string& out) {
    if (count > input.size()) {
        return false;
    }
    out.assign(reinterpret_cast<const char*>(input.data()), count);
    input = input.subspan(count);
    return true;
}

bool read_u8(std::span<const uint8_t>& input, uint8_t& out) {
    if (input.empty()) {
        return false;
    }
    out = input.front();
    input = input.subspan(1);
    return true;
}

void write_item_id(std::vector<uint8_t>& out, ItemId id) {
    write_varint_u64(out, id.client_id);
    write_varint_u32(out, id.clock);
}

bool read_item_id(std::span<const uint8_t>& input, ItemId& out) {
    return read_varint_u64(input, out.client_id) && read_varint_u32(input, out.clock);
}

void write_operation_into(std::vector<uint8_t>& out, const Operation& op) {
    uint8_t flags = static_cast<uint8_t>(op.kind);
    if (op.kind == Operation::Kind::Insert) {
        if (op.left_origin.has_value()) {
            flags |= 0x02U;
        }
        if (op.right_origin.has_value()) {
            flags |= 0x04U;
        }
    }
    out.push_back(flags);
    write_item_id(out, op.id);
    if (op.kind == Operation::Kind::Insert) {
        if (op.left_origin.has_value()) {
            write_item_id(out, *op.left_origin);
        }
        if (op.right_origin.has_value()) {
            write_item_id(out, *op.right_origin);
        }
        write_varint_u64(out, static_cast<uint64_t>(op.text.size()));
        const auto* raw = reinterpret_cast<const uint8_t*>(op.text.data());
        out.insert(out.end(), raw, raw + op.text.size());
    } else {
        write_varint_u32(out, op.delete_len);
    }
}

bool read_operation_from(std::span<const uint8_t>& input, Operation& op) {
    uint8_t flags = 0;
    if (!read_u8(input, flags)) {
        return false;
    }
    uint8_t kind_raw = flags & 0x01U;
    op.kind = kind_raw == 0 ? Operation::Kind::Insert : Operation::Kind::Delete;
    if (!read_item_id(input, op.id)) {
        return false;
    }
    if (op.kind == Operation::Kind::Insert) {
        if ((flags & 0x02U) != 0) {
            ItemId left{};
            if (!read_item_id(input, left)) {
                return false;
            }
            op.left_origin = left;
        } else {
            op.left_origin.reset();
        }
        if ((flags & 0x04U) != 0) {
            ItemId right{};
            if (!read_item_id(input, right)) {
                return false;
            }
            op.right_origin = right;
        } else {
            op.right_origin.reset();
        }
        uint64_t len = 0;
        if (!read_varint_u64(input, len) || len > input.size()) {
            return false;
        }
        if (!read_bytes(input, static_cast<size_t>(len), op.text)) {
            return false;
        }
        op.delete_len = 0;
    } else {
        op.left_origin.reset();
        op.right_origin.reset();
        op.text.clear();
        if (!read_varint_u32(input, op.delete_len)) {
            return false;
        }
    }
    return true;
}

}

void write_varint_u64(std::vector<uint8_t>& out, uint64_t value) {
    while (value >= 0x80ULL) {
        out.push_back(static_cast<uint8_t>((value & 0x7FULL) | 0x80ULL));
        value >>= 7U;
    }
    out.push_back(static_cast<uint8_t>(value));
}

void write_varint_u32(std::vector<uint8_t>& out, uint32_t value) {
    write_varint_u64(out, static_cast<uint64_t>(value));
}

bool read_varint_u64(std::span<const uint8_t>& input, uint64_t& out) {
    uint64_t result = 0;
    uint32_t shift = 0;
    for (size_t i = 0; i < 10; ++i) {
        if (input.empty()) {
            return false;
        }
        uint8_t byte = input.front();
        input = input.subspan(1);
        if (i == 9 && (byte & 0xFEU) != 0) {
            return false;
        }
        result |= static_cast<uint64_t>(byte & 0x7FU) << shift;
        if ((byte & 0x80U) == 0) {
            out = result;
            return true;
        }
        shift += 7U;
    }
    return false;
}

bool read_varint_u32(std::span<const uint8_t>& input, uint32_t& out) {
    uint64_t v = 0;
    if (!read_varint_u64(input, v)) {
        return false;
    }
    if (v > std::numeric_limits<uint32_t>::max()) {
        return false;
    }
    out = static_cast<uint32_t>(v);
    return true;
}

std::vector<uint8_t> encode_state_vector(const StateVector& sv) {
    std::vector<uint8_t> out;
    write_varint_u64(out, static_cast<uint64_t>(sv.size()));
    for (const auto& [cid, clock] : sv.entries()) {
        write_varint_u64(out, cid);
        write_varint_u32(out, clock);
    }
    return out;
}

std::optional<StateVector> decode_state_vector(std::span<const uint8_t> data) {
    uint64_t count = 0;
    if (!read_varint_u64(data, count)) {
        return std::nullopt;
    }
    StateVector sv;
    for (uint64_t i = 0; i < count; ++i) {
        uint64_t cid = 0;
        uint32_t clock = 0;
        if (!read_varint_u64(data, cid) || !read_varint_u32(data, clock)) {
            return std::nullopt;
        }
        sv.update(cid, clock);
    }
    if (!data.empty()) {
        return std::nullopt;
    }
    return sv;
}

std::vector<uint8_t> encode_operation(const Operation& op) {
    std::vector<uint8_t> out;
    write_operation_into(out, op);
    return out;
}

std::optional<Operation> decode_operation(std::span<const uint8_t> data) {
    Operation op;
    if (!read_operation_from(data, op) || !data.empty()) {
        return std::nullopt;
    }
    return op;
}

std::vector<uint8_t> encode_delta(const YataDoc& doc, const StateVector& remote_sv) {
    std::vector<Operation> inserts = doc.collect_missing_inserts(remote_sv);
    std::vector<Operation> deletes = doc.collect_deletes();

    std::vector<uint8_t> out;
    write_varint_u64(out, static_cast<uint64_t>(inserts.size()));
    for (const auto& op : inserts) {
        write_operation_into(out, op);
    }
    write_varint_u64(out, static_cast<uint64_t>(deletes.size()));
    for (const auto& del : deletes) {
        write_varint_u64(out, del.id.client_id);
        write_varint_u32(out, del.id.clock);
        write_varint_u32(out, del.delete_len);
    }
    return out;
}

bool apply_delta(YataDoc& doc, std::span<const uint8_t> data) {
    uint64_t insert_count = 0;
    if (!read_varint_u64(data, insert_count)) {
        return false;
    }
    std::vector<Operation> inserts;
    if (insert_count > data.size()) {
        return false;
    }
    inserts.reserve(static_cast<size_t>(insert_count));
    for (uint64_t i = 0; i < insert_count; ++i) {
        Operation op;
        if (!read_operation_from(data, op) || op.kind != Operation::Kind::Insert) {
            return false;
        }
        inserts.push_back(std::move(op));
    }

    uint64_t delete_count = 0;
    if (!read_varint_u64(data, delete_count)) {
        return false;
    }
    if (delete_count > data.size()) {
        return false;
    }
    std::vector<Operation> deletes;
    deletes.reserve(static_cast<size_t>(delete_count));
    for (uint64_t i = 0; i < delete_count; ++i) {
        Operation op;
        op.kind = Operation::Kind::Delete;
        if (!read_varint_u64(data, op.id.client_id) ||
            !read_varint_u32(data, op.id.clock) ||
            !read_varint_u32(data, op.delete_len)) {
            return false;
        }
        deletes.push_back(std::move(op));
    }

    if (!data.empty()) {
        return false;
    }

    for (const auto& op : inserts) {
        doc.integrate(op);
    }
    for (const auto& del : deletes) {
        doc.integrate(del);
    }
    return true;
}

}
