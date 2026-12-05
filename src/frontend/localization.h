#pragma once

#include <stdexcept>
#include <string>

namespace acex1::frontend {

enum class Language { English, Japanese };

enum class Message {
#define ACEX1_UI(id, english, japanese) id,
#include "ui_messages.inc"
#undef ACEX1_UI
};

const char* text(Language language, Message message);

class UiError : public std::runtime_error {
public:
    explicit UiError(Message message, std::string detail = {});
    std::string localized(Language language) const;

private:
    Message message_;
    std::string detail_;
};

std::string errorText(Language language, const std::exception& error);

} // namespace acex1::frontend
