#include "iso8583_parser.hpp"

#include <utility>
#include <algorithm>

#include "json.hpp"

namespace payment_gateway {

Iso8583Parser::Iso8583Parser(FieldTable fields)
    : fields_(std::move(fields)) {}

Iso8583Parser::FieldTable Iso8583Parser::nibss_fields() {
    // TODO 4: Describe the supported NIBSS Data Elements.
    // Example syntax (check the specification before entering a DE):
    // table[3] = {FieldFormat::fixed, 6};
    // For FIXED, 'maximum' is the exact field width.
    // For LLVAR/LLLVAR, 'maximum' is the largest allowed data length.

    FieldTable table{};

    // Load the .json file and parse it to fill the table with the correct FieldSpec values.
    nlohmann::json json_data = nlohmann::json::parse("public/NIBSSFieldTable.json");
    for (const auto& [key, value] : json_data.items()) {
        std::size_t de = std::stoul(key);
        FieldFormat format = static_cast<FieldFormat>(value["fieldformat"].get<int>());
        std::size_t maximum = value["maximum"].get<std::size_t>();
        table[de] = {format, maximum};
    }

    return table;
}

std::string Iso8583Parser::parse_fixed(const std::string& wire,
                                       std::size_t& offset,
                                       std::size_t length) {
    // TODO 1: Check the remaining bytes, extract and advance the offset.
    // Secure coding hint: check 'offset > wire.size()' FIRST. Then compare
    // 'length > wire.size() - offset' to avoid addition overflow.
    if (offset >= wire.size()) {
        throw ParseError("parse_fixed: offset exceeds wire size");
    }

    if (length > wire.size() - offset) {
        throw ParseError("parse_fixed: length exceeds remaining wire size");
    }
    std::string result = wire.substr(offset, length);
    offset += length;
    return result;
}

std::string Iso8583Parser::parse_llvar(const std::string& wire,
                                       std::size_t& offset,
                                       std::size_t maximum) {
    // TODO 2: Read and validate a TWO-digit decimal length prefix.
    // Reject non-digits, oversized lengths and truncated values.

    // Parse and verify length prefix
    std::size_t length = _parse_lvar_length(wire, offset, maximum, 2);

    // Parse the field value
    std::string value = parse_fixed(wire, offset, length);
    return value;
} 

std::string Iso8583Parser::parse_lllvar(const std::string& wire,
                                        std::size_t& offset,
                                        std::size_t maximum) {
    // TODO 2: Same operation, with a THREE-digit decimal length prefix.
    // Consider sharing a private helper with parse_llvar.

    // Parse and verify length prefix
    std::size_t length = _parse_lvar_length(wire, offset, maximum, 3);

    // Parse the field value
    std::string value = parse_fixed(wire, offset, length);
    return value;
}

Iso8583Parser::PresenceMap Iso8583Parser::parse_bitmaps(
    const std::string& wire, std::size_t& offset) {
    // TODO 3: Decode primary and optional secondary ASCII-hex bitmaps.
    // Validate hex characters and guard every read against truncation.

    PresenceMap present{};

    // Read the primary bitmap (16 hex characters)
    std::string primary_bitmap = parse_fixed(wire, offset, 16);
    bool has_secondary = false;
    _parse_bitmap(primary_bitmap, present, has_secondary, false);
    
    // If the first bit of the primary bitmap is set, read the secondary bitmap
    if (has_secondary) {
        std::string secondary_bitmap = parse_fixed(wire, offset, 16);
        _parse_bitmap(secondary_bitmap, present, has_secondary, true);
    }

    return present;
}

ParsedMessage Iso8583Parser::parse(const std::string& payload) const {
    // TODO 5:
    // 1. Extract exactly four bytes of MTI.
    // 2. Decode bitmap(s).
    // 3. For each present DE, look up fields_[de].
    // 4. Dispatch to FIXED, LLVAR or LLLVAR.
    // 5. Reject unsupported DEs and extra bytes after the last field.
    // 6. Return only a complete ParsedMessage.

    ParsedMessage message;

    // Extract the MTI
    std::size_t offset = 0;
    std::string mti = _parse_mti(payload, offset);
    message.mti = mti;

    // Decode the bitmaps
    PresenceMap present = parse_bitmaps(payload, offset);
    message.present = present;

    // Parse each present field
    for (std::size_t de = 1; de < fields_.size(); ++de) {
        if (present[de]) {
            const FieldSpec& field = fields_[de];
            switch (field.format) {
                case FieldFormat::fixed:
                    message.fields[de] = parse_fixed(payload, offset, field.maximum);
                    break;
                case FieldFormat::llvar:
                    message.fields[de] = parse_llvar(payload, offset, field.maximum);
                    break;
                case FieldFormat::lllvar:
                    message.fields[de] = parse_lllvar(payload, offset, field.maximum);
                    break;
                default:
                    throw ParseError("parse: unsupported field format");
            }
        }
    }

    return message;
}

std::size_t Iso8583Parser::_parse_lvar_length(const std::string &wire, 
                                              std::size_t &offset,
                                              std::size_t maximum,
                                              std::size_t length_digits){
    std::string length_str = parse_fixed(wire, offset, length_digits);
    if (length_str.empty()) {
        throw ParseError("parse_lvar_length: failed to read length");
    }

    if (!std::all_of(length_str.begin(), length_str.end(), ::isdigit)) {
        throw ParseError("parse_lvar_length: non-digit character in length");
    }

    std::size_t length = std::stoul(length_str);
    if (length > maximum) {
        throw ParseError("parse_lvar_length: length exceeds maximum");
    }
    return length;
}

void Iso8583Parser::_parse_bitmap(const std::string &bitmap, 
                                  PresenceMap &present,
                                  bool &has_secondary,
                                  bool is_secondary)
{
    if(!std::all_of(bitmap.begin(), bitmap.end(), ::isxdigit)) {
        throw ParseError("parse_bitmaps: invalid bitmap");
    }

    for (std::size_t i = 0; i < bitmap.size(); ++i) {
        char hex_char = bitmap[i];
        int value = std::stoi(std::string(1, hex_char), nullptr, 16);
        for (int bit = 0; bit < 4; ++bit) {
            bool is_set = (value & (1 << (3 - bit))) != 0;
            std::size_t field_index = i * 4 + bit + 1; // +1 because DEs are 1-indexed
            if (field_index < present.size()) {
                if(is_secondary) {
                    field_index += 64; // Adjust for secondary bitmap
                }

                if(i == 0 && is_set && field_index == 1 && !is_secondary) {
                    has_secondary = true;
                    continue; // Skip DE1, which is the secondary bitmap indicator
                }

                present[field_index] = is_set;
            }
        }
    }
}

std::string Iso8583Parser::_parse_mti(const std::string &wire, 
                                      std::size_t &offset)
{
    std::string mti = parse_fixed(wire, offset, 4);
    if(!std::all_of(mti.begin(), mti.end(), ::isdigit)) {
        throw ParseError("parse_mti: MTI must be 4 digits");
    }

    return mti;
}

} // namespace payment_gateway
