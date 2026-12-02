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

# Secure coding questions
1. A FIXED field contains only five bytes, but its specification requires six. Why is it unsafe to call substr(offset, 6) without first checking the remaining length? Describe a safe bounds check.
A= Because the message is incomplete or truncated. If you read more bytes than the actual message, there will be an overflow to the next element or even out of the entire message, reading information that isn't correct and causing a cascade. Before reading, you always have to check that the length of the received message matches with the specification.

2. Why can if (offset + length > wire.size()) be an unsafe bounds check when offset and length use std::size_t? Write an equivalent check that avoids integer overflow.
A=  Because std::size_t is an unsigned type, so if you add more than its max size it can cause an integer overflow. It is safer to substract instead of adding, separating it in two operations to verify the offset and the length (offset > wire.size() and length > wire.size() - offset)

3. A function copies 24 incoming bytes into char buffer[16]. Explain the memory-safety violation and how memory corruption might, under some conditions, lead to arbitrary code execution. Name one coding-level defense.
A= This causes a buffer overflow,as the copy will overwrite adjacent memory, corrupting other variables. This could overwrite a return address, which could redirect the program execution to malicious code. A defense for this is to verify that the data fits in the destination buffer before trying to copy.

4. A parser allocates std::vector<char> buffer(32) and then calls std::memcpy(buffer.data(), input, declared_length), where declared_length comes from the incoming message. Identify the buffer overflow risk and explain which checks must happen before the copy.
A= It is the same case as the third question. The declared_length may be greater than the allocated memory for the vector, and using memcpy will write beyond the vector's memory buffer, overwriting adjacent memory and corrupting other variables. One must first check that the declared length of the message fits within the container and that the actual input matches with the declared length before trying to copy.

5. A developer writes std::printf(received_text) to log an ISO 8583 field. Explain how an attacker could abuse this format-string injection mistake. Why is std::printf("%s", received_text) safer, and what additional precautions are needed when logging untrusted strings?
A= In the first way, the text is interpreted as a format string instead of an ordinary text, so an attacker can abuse this by using format specifiers like %x and %n to read memory, find sensitive information or modify memory. Explicitly specifying the format string is safer because the message is treated as a normal text instead of reading it as a format string. Other precautions can be validating the input before logging it, and avoiding logging sensitive information.
