# Week 10, Day 3 — ISO 8583 Parser (C++17)

This repository begins with the **completed Day 2 TCP gateway**. Its networking
code is provided so that you can concentrate on the ISO 8583 message parser.

## What you receive

- `include/iso8583_parser.hpp`: the complete public class interface and its contracts.
- `src/iso8583_parser.cpp`: function bodies with numbered `TODO` markers.
- `include/{session,gateway,logger}.hpp` and corresponding `.cpp` files:
  the working Day 2 reference gateway.
- `CMakeLists.txt`: builds the gateway and the standalone parser library.
- `tests/parser_tests.cpp`: public tests for the parser.
- `Day_03_Student_Worksheet.md`: assignment and five secure-coding questions.

## Build

```sh
cmake -S . -B build
cmake --build build
ctest --test-dir build --output-on-failure
```

The starter **compiles**, but the parser tests intentionally fail until the
`TODO` implementations are complete.

## Important boundaries

1. The parser receives an entire ISO **payload**. Do not include the two-byte
   TCP length header in `Iso8583Parser::parse()`.
2. Use the NIBSS POS Interface v1.16 specification supplied in the lab.
   Never assume that another ISO 8583 profile has identical field formats.
   The [official NIBSS specification](https://nibss-plc.com.ng/wp-content/uploads/2023/03/pos-interface-specification-ver-1-161.pdf)
   is also available online.
3. The bitmap in this exercise uses 16 ASCII hexadecimal characters per
   64-bit bitmap. Support primary and secondary bitmaps.
4. Only decode fields. No Luhn checks, authorization logic, SQL, or response
   generation is required today.
5. Do not silently accept truncated data, unknown fields or leftover bytes.
   Throw `ParseError` and do not return partial results.
6. The Day 2 gateway continues forwarding bytes unchanged. The parser is a
   separate component; do not modify transaction contents while parsing.

Keep the given class and function signatures. Automated grading calls them
directly, so replacing the interface will make otherwise working code harder
to grade.

## Secure Coding Questions

**1. A FIXED field contains only five bytes, but its specification requires six. Why is it unsafe to call substr(offset, 6) without first checking the remaining length? Describe a safe bounds check.**
Without checking, `substr()` will just return the 5 bytes it found instead of throwing an error. This silently shifts the read cursor, causing all subsequent fields to be parsed from the wrong positions. A safe bounds check is to check `if (offset > wire.size() || length > wire.size() - offset)` before extracting.

**2. Why can if (offset + length > wire.size()) be an unsafe bounds check when offset and length use std::size_t? Write an equivalent check that avoids integer overflow.**
Because `std::size_t` is unsigned, adding `offset` and `length` can cause an integer overflow if the sum exceeds the maximum value. This wraps around to a very small number, bypassing the check. The safe equivalent is `if (offset > wire.size() || length > wire.size() - offset)` because subtraction won't overflow.

**3. A function copies 24 incoming bytes into char buffer[16]. Explain the memory-safety violation and how memory corruption might, under some conditions, lead to arbitrary code execution. Name one coding-level defense.**
This is a stack buffer overflow. The copy writes 8 bytes past the end of the array, overwriting adjacent memory. If this overwrites a function's return address, an attacker could redirect execution to their own code. A coding-level defense is using a safer container like `std::array` combined with bounds-checked copying (like `std::copy_n`).

**4. A parser allocates std::vector<char> buffer(32) and then calls std::memcpy(buffer.data(), input, declared_length), where declared_length comes from the incoming message. Identify the buffer overflow risk and explain which checks must happen before the copy.**
If `declared_length` is greater than 32, `memcpy` writes past the heap allocation, causing memory corruption. Before copying, you must check that `declared_length` is less than or equal to the buffer size, and that the source data actually contains that many bytes.

**5. A developer writes std::printf(received_text) to log an ISO 8583 field. Explain how an attacker could abuse this format-string injection mistake. Why is std::printf("%s", received_text) safer, and what additional precautions are needed when logging untrusted strings?**
If the attacker sends format specifiers like `%s` or `%n`, `printf` will interpret them as instructions, reading memory or writing to arbitrary addresses. Using `"%s"` forces the text to be treated only as data. When logging, you should also escape control characters to prevent log injection and mask sensitive data like PANs.