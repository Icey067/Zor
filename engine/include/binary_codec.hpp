#pragma once

#include "types.hpp"
#include "yata_doc.hpp"

#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <vector>

namespace crdt::codec {

void write_varint_u64(std::vector<uint8_t>& out, uint64_t value);
void write_varint_u32(std::vector<uint8_t>& out, uint32_t value);

bool read_varint_u64(std::span<const uint8_t>& input, uint64_t& out);
bool read_varint_u32(std::span<const uint8_t>& input, uint32_t& out);

std::vector<uint8_t> encode_state_vector(const StateVector& sv);
std::optional<StateVector> decode_state_vector(std::span<const uint8_t> data);

std::vector<uint8_t> encode_operation(const Operation& op);
std::optional<Operation> decode_operation(std::span<const uint8_t> data);

std::vector<uint8_t> encode_delta(const YataDoc& doc, const StateVector& remote_sv);
bool apply_delta(YataDoc& doc, std::span<const uint8_t> data);

}
