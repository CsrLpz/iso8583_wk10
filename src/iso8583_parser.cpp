#include "iso8583_parser.hpp"

#include <utility>

namespace payment_gateway {

    Iso8583Parser::Iso8583Parser(FieldTable fields)
        : fields_(std::move(fields)) {}

    Iso8583Parser::FieldTable Iso8583Parser::nibss_fields() {
        FieldTable table{};

        // TODO 4: Describe the supported NIBSS Data Elements.
        // Example syntax (check the specification before entering a DE):
        // table[3] = {FieldFormat::fixed, 6};
        // For FIXED, 'maximum' is the exact field width.
        // For LLVAR/LLLVAR, 'maximum' is the largest allowed data length.

        table[2]   = {FieldFormat::llvar, 19};   // PAN
        table[3]   = {FieldFormat::fixed, 6};    // Processing code
        table[4]   = {FieldFormat::fixed, 12};   // Amount, transaction
        table[7]   = {FieldFormat::fixed, 10};   // Transmission date and time
        table[11]  = {FieldFormat::fixed, 6};   // Systems trace audit number
        table[12]  = {FieldFormat::fixed, 6};   // Time, local transaction
        table[13]  = {FieldFormat::fixed, 4};   // Date, local transaction
        table[14]  = {FieldFormat::fixed, 4};   // Date, expiration
        table[18]  = {FieldFormat::fixed, 4};   // Merchant's type
        table[22]  = {FieldFormat::fixed, 3};   // POS entry mode
        table[25]  = {FieldFormat::fixed, 2};   // POS condition code
        table[32]  = {FieldFormat::llvar, 11};  // Acquiring institution id
        table[35]  = {FieldFormat::llvar, 37};  // Track 2 data
        table[37]  = {FieldFormat::fixed, 12};  // Retrieval reference number
        table[39]  = {FieldFormat::fixed, 2};   // Response code
        table[41]  = {FieldFormat::fixed, 8};   // Card acceptor terminal id
        table[42]  = {FieldFormat::fixed, 15};  // Card acceptor id code
        table[49]  = {FieldFormat::fixed, 3};   // Currency code, transaction
        table[55]  = {FieldFormat::lllvar, 510};// ICC data
        table[123] = {FieldFormat::lllvar, 15};// POS data code

        return table;
    }

    std::string Iso8583Parser::parse_fixed(const std::string& wire,
                                        std::size_t& offset,
                                        std::size_t length) {
        // TODO 1: Check the remaining bytes, extract and advance the offset.
        // Secure coding hint: check 'offset > wire.size()' FIRST. Then compare
        // 'length > wire.size() - offset' to avoid addition overflow.
        
        if (offset > wire.size() || length > wire.size() - offset)
            throw ParseError("truncated FIXED field");
        std::string value = wire.substr(offset, length);
        offset += length;
        return value;
    }

    std::string Iso8583Parser::parse_llvar(const std::string& wire,
                                        std::size_t& offset,
                                        std::size_t maximum) {
        // TODO 2: Read and validate a TWO-digit decimal length prefix.
        // Reject non-digits, oversized lengths and truncated values.
        if (offset > wire.size() || 2 > wire.size() - offset)
            throw ParseError("truncated LLVAR length");
        
        std::string prefix = wire.substr(offset, 2);
        if (prefix.find_first_not_of("0123456789") != std::string::npos)
            throw ParseError("non-digit LLVAR length");
            
        std::size_t len = std::stoul(prefix);
        if (len > maximum)
            throw ParseError("LLVAR length exceeds maximum");
            
        offset += 2;
        if (offset > wire.size() || len > wire.size() - offset)
            throw ParseError("truncated LLVAR value");
            
        std::string value = wire.substr(offset, len);
        offset += len;
        return value;
    }

    std::string Iso8583Parser::parse_lllvar(const std::string& wire,
                                            std::size_t& offset,
                                            std::size_t maximum) {
        // TODO 2: Same operation, with a THREE-digit decimal length prefix.
        // Consider sharing a private helper with parse_llvar.
        
        if (offset > wire.size() || 3 > wire.size() - offset)
            throw ParseError("truncated LLLVAR length");
        
        std::string prefix = wire.substr(offset, 3);
        if (prefix.find_first_not_of("0123456789") != std::string::npos)
            throw ParseError("non-digit LLLVAR length");
            
        std::size_t len = std::stoul(prefix);
        if (len > maximum)
            throw ParseError("LLLVAR length exceeds maximum");
            
        offset += 3;
        if (offset > wire.size() || len > wire.size() - offset)
            throw ParseError("truncated LLLVAR value");
            
        std::string value = wire.substr(offset, len);
        offset += len;
        return value;
    }

    Iso8583Parser::PresenceMap Iso8583Parser::parse_bitmaps(
        const std::string& wire, std::size_t& offset) {
        // TODO 3: Decode primary and optional secondary ASCII-hex bitmaps.
        // Validate hex characters and guard every read against truncation.
        
        PresenceMap present{};
        
        auto hex_to_int = [](char c) -> int {
            if (c >= '0' && c <= '9') return c - '0';
            if (c >= 'A' && c <= 'F') return c - 'A' + 10;
            if (c >= 'a' && c <= 'f') return c - 'a' + 10;
            throw ParseError("invalid hex character in bitmap");
        };

        if (offset > wire.size() || 16 > wire.size() - offset)
            throw ParseError("truncated primary bitmap");

        std::string primary = wire.substr(offset, 16);
        offset += 16;

        int de = 1;
        for (int i = 0; i < 16; ++i) {
            int val = hex_to_int(primary[i]);
            for (int bit = 3; bit >= 0; --bit) {
                if ((val >> bit) & 1) {
                    if (de != 1) present[de] = true;
                }
                de++;
            }
        }

        if ((hex_to_int(primary[0]) >> 3) & 1) {
            if (offset > wire.size() || 16 > wire.size() - offset)
                throw ParseError("truncated secondary bitmap");
                
            std::string secondary = wire.substr(offset, 16);
            offset += 16;

            de = 65;
            for (int i = 0; i < 16; ++i) {
                int val = hex_to_int(secondary[i]);
                for (int bit = 3; bit >= 0; --bit) {
                    if ((val >> bit) & 1) present[de] = true;
                    de++;
                }
            }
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
        
        ParsedMessage result;
        std::size_t offset = 0;

        // 1. Extract MTI (4 bytes)
        if (offset > payload.size() || 4 > payload.size() - offset)
            throw ParseError("truncated MTI");
        result.mti = payload.substr(offset, 4);
        offset += 4;

        // 2. Decode bitmap(s)
        result.present = parse_bitmaps(payload, offset);

        // 3. Loop through present DEs and extract
        for (std::size_t de = 2; de < 129; ++de) {
            if (result.present[de]) {
                const auto& spec = fields_[de];
                if (spec.format == FieldFormat::unused)
                    throw ParseError("unsupported DE: " + std::to_string(de));

                if (spec.format == FieldFormat::fixed) {
                    result.fields[de] = parse_fixed(payload, offset, spec.maximum);
                } else if (spec.format == FieldFormat::llvar) {
                    result.fields[de] = parse_llvar(payload, offset, spec.maximum);
                } else if (spec.format == FieldFormat::lllvar) {
                    result.fields[de] = parse_lllvar(payload, offset, spec.maximum);
                }
            }
        }

        // 4. Reject trailing bytes
        if (offset != payload.size())
            throw ParseError("trailing bytes in message");

        return result;
    }

} // namespace payment_gateway