#include "localization.h"

#include <utility>

namespace acex1::frontend {

const char* text(Language language, Message message)
{
    static constexpr const char* messages[][2]{
#define ACEX1_UI(id, english, japanese) {english, japanese},
#include "ui_messages.inc"
#undef ACEX1_UI
    };
    return messages[static_cast<unsigned>(message)][static_cast<unsigned>(language)];
}

UiError::UiError(Message message, std::string detail)
    : std::runtime_error(detail.empty() ? text(Language::English, message)
                                      : std::string(text(Language::English, message)) + ": " + detail),
      message_(message), detail_(std::move(detail))
{
}

std::string UiError::localized(Language language) const
{
    if (language == Language::English) return what();
    return detail_.empty() ? text(language, message_) : std::string(text(language, message_)) + "\n" + detail_;
}

std::string errorText(Language language, const std::exception& error)
{
    if (const auto* localized = dynamic_cast<const UiError*>(&error)) return localized->localized(language);
    return error.what();
}

} // namespace acex1::frontend
