#pragma once

#include "device_web/journal.hpp"
#include "event_journal/store.hpp"

namespace device_web {
class JournalStorePort final : public JournalPort {
public:
    explicit JournalStorePort(event_journal::Store& store) : store_(store) {}
    JournalResult read(JournalCursor after, size_t limit, JournalPage* page) override;
    JournalResult read_before(JournalCursor before, size_t limit, JournalPage* page) override;
private:
    JournalResult read_page(JournalCursor cursor, size_t limit, JournalPage* page, bool reverse);
    event_journal::Store& store_;
};
}
