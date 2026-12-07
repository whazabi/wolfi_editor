#pragma once

#include <cstddef>
#include <string>
#include <string_view>

namespace wolfi::text {

inline constexpr char32_t kReplacementCharacter = 0xFFFD;

// True for the 10xxxxxx bytes that continue a multi-byte UTF-8 sequence.
[[nodiscard]] inline bool IsUtf8Continuation(char byte)
{
  return (static_cast<unsigned char>(byte) & 0xC0) == 0x80;
}

// Decodes the code point starting at text[index] and advances index past it. A malformed or truncated
// sequence yields U+FFFD and advances by one byte, so every byte is consumed exactly once.
[[nodiscard]] inline char32_t DecodeUtf8(std::string_view text, size_t& index)
{
  const auto lead = static_cast<unsigned char>(text[index]);
  if (lead < 0x80) {
    ++index;
    return lead;
  }

  size_t length = 0;
  char32_t codepoint = 0;
  char32_t minimum = 0;
  if ((lead & 0xE0) == 0xC0) {
    length = 2;
    codepoint = lead & 0x1F;
    minimum = 0x80;
  }
  else if ((lead & 0xF0) == 0xE0) {
    length = 3;
    codepoint = lead & 0x0F;
    minimum = 0x800;
  }
  else if ((lead & 0xF8) == 0xF0) {
    length = 4;
    codepoint = lead & 0x07;
    minimum = 0x10000;
  }
  else {
    ++index;
    return kReplacementCharacter;
  }

  if (index + length > text.size()) {
    ++index;
    return kReplacementCharacter;
  }
  for (size_t offset = 1; offset < length; ++offset) {
    const char byte = text[index + offset];
    if (!IsUtf8Continuation(byte)) {
      ++index;
      return kReplacementCharacter;
    }
    codepoint = (codepoint << 6) | (static_cast<unsigned char>(byte) & 0x3F);
  }
  // Overlong encodings, surrogates and values beyond Unicode are invalid.
  if (codepoint < minimum || codepoint > 0x10FFFF || (codepoint >= 0xD800 && codepoint <= 0xDFFF)) {
    ++index;
    return kReplacementCharacter;
  }
  index += length;
  return codepoint;
}

// Appends the UTF-8 encoding of codepoint (U+FFFD for invalid values).
inline void AppendUtf8(std::string& out, char32_t codepoint)
{
  if (codepoint > 0x10FFFF || (codepoint >= 0xD800 && codepoint <= 0xDFFF)) {
    codepoint = kReplacementCharacter;
  }
  if (codepoint < 0x80) {
    out += static_cast<char>(codepoint);
  }
  else if (codepoint < 0x800) {
    out += static_cast<char>(0xC0 | (codepoint >> 6));
    out += static_cast<char>(0x80 | (codepoint & 0x3F));
  }
  else if (codepoint < 0x10000) {
    out += static_cast<char>(0xE0 | (codepoint >> 12));
    out += static_cast<char>(0x80 | ((codepoint >> 6) & 0x3F));
    out += static_cast<char>(0x80 | (codepoint & 0x3F));
  }
  else {
    out += static_cast<char>(0xF0 | (codepoint >> 18));
    out += static_cast<char>(0x80 | ((codepoint >> 12) & 0x3F));
    out += static_cast<char>(0x80 | ((codepoint >> 6) & 0x3F));
    out += static_cast<char>(0x80 | (codepoint & 0x3F));
  }
}

// Number of code points in text (malformed bytes count as one each, as DecodeUtf8 reads them).
[[nodiscard]] inline size_t CodepointCount(std::string_view text)
{
  size_t count = 0;
  for (size_t index = 0; index < text.size();) {
    (void)DecodeUtf8(text, index);
    ++count;
  }
  return count;
}

}  // namespace wolfi::text
