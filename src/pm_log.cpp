// PresentData's logging macros are disabled. MSVC can still emit references
// to these two methods in template cleanup paths. No file/IPC logger or cereal.
#include <IntelPresentMon/CommonUtilities/log/EntryBuilder.h>
namespace pmon::util::log {
static_assert(Level::PMLOG_BUILD_LEVEL == Level::None);
EntryBuilder::~EntryBuilder() = default;
EntryBuilder& EntryBuilder::note(std::string) noexcept { return *this; }
}
