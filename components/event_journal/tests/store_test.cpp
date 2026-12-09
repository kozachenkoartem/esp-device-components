#include "event_journal/store.hpp"
#include "event_journal/publisher.hpp"
#include <cstdlib>
#include <memory>
#include <thread>
#include <vector>

namespace {
using namespace event_journal;
using TestPublisher = Publisher<Record, Store, Page, Cursor, Result>;
struct Observer final : Subscriber<Record> {
    bool on_audit_record(const Record& record) override { seen.push_back(record.id.sequence); return true; }
    std::vector<uint64_t> seen;
};
struct TailOnlyStore {
    static constexpr size_t kRecordCapacity = event_journal::kRecordCapacity;
    Result tail_cursor(Cursor* tail) { *tail = {1, 512}; return Result::Ok; }
    Result read_after(Cursor, size_t, Page*) { return Result::Unavailable; }
};
bool same_key(const Record& a, const Record& b) { return a.bytes[32] == b.bytes[32]; }
void require(bool condition) { if (!condition) std::abort(); }
class ChangingStorage final : public Storage {
public:
    size_t size() const override { return memory.size(); }
    Result read(size_t offset, void* data, size_t size) const override
    {
        const auto result = memory.read(offset, data, size);
        if (enabled && offset == kDataOffset && size == kRecordSize && ++reads == 2)
            static_cast<uint8_t*>(data)[32] ^= 1;
        return result;
    }
    Result write(size_t offset, const void* data, size_t size) override { return memory.write(offset, data, size); }
    Result erase(size_t offset, size_t size) override { return memory.erase(offset, size); }
    MemoryStorage memory;
    bool enabled = false;
    mutable int reads = 0;
};
class CountingStorage final : public Storage {
public:
    size_t size() const override { return memory.size(); }
    Result read(size_t offset, void* data, size_t size) const override { ++reads; return memory.read(offset, data, size); }
    Result write(size_t offset, const void* data, size_t size) override { return memory.write(offset, data, size); }
    Result erase(size_t offset, size_t size) override { return memory.erase(offset, size); }
    MemoryStorage memory;
    mutable size_t reads = 0;
};
}

int main()
{
    using namespace event_journal;
    {
        MemoryStorage reverse_storage;
        Store reverse_store(reverse_storage);
        require(reverse_store.initialize() == Result::Ok);
        std::vector<uint64_t> seen;
        const auto sink = [](const Record& record, void* context) { static_cast<std::vector<uint64_t>*>(context)->push_back(record.id.sequence); };
        Cursor next;
        bool more = false;
        require(reverse_store.visit_before({}, 2, sink, nullptr, &seen, &next, &more) == Result::Ok && seen.empty() && !more);
        for (int i = 0; i < 4; ++i) { Record record; require(reverse_store.append(&record) == Result::Ok); }
        require(reverse_store.visit_before({}, 2, sink, nullptr, &seen, &next, &more) == Result::Ok);
        require(seen == std::vector<uint64_t>({4, 3}) && more && next.sequence == 3);
        Store::Snapshot snapshot;
        require(reverse_store.snapshot(&snapshot) == Result::Ok);
        Record concurrent;
        require(reverse_store.append(&concurrent) == Result::Ok);
        std::vector<uint64_t> snapshot_events;
        Cursor snapshot_cursor;
        require(reverse_store.visit_snapshot_after(snapshot, {}, 8, sink, nullptr, &snapshot_events, &snapshot_cursor, &more) == Result::Ok &&
                snapshot_events == std::vector<uint64_t>({1, 2, 3, 4}) && !more && snapshot_cursor.sequence == 4);
        seen.clear();
        require(reverse_store.visit_before(next, 2, sink, nullptr, &seen, &next, &more) == Result::Ok);
        require(seen == std::vector<uint64_t>({2, 1}) && !more && next.sequence == 1);
        require(reverse_store.clear() == Result::Ok);
        require(reverse_store.visit_before(next, 2, sink, nullptr, &seen, &next, &more) == Result::Invalid);
        require(reverse_store.visit_snapshot_after(snapshot, {}, 2, sink, nullptr, &seen, &next, &more) == Result::Invalid);
    }
    {
        CountingStorage counted;
        Store store(counted);
        require(store.initialize() == Result::Ok);
        for (int i = 0; i < 4; ++i) { Record record; require(store.append(&record) == Result::Ok); }
        Store::Snapshot snapshot;
        require(store.snapshot(&snapshot) == Result::Ok);
        const auto initial_reads = counted.reads;
        std::vector<uint64_t> seen;
        const auto sink = [](const Record& record, void* context) { static_cast<std::vector<uint64_t>*>(context)->push_back(record.id.sequence); };
        Cursor next;
        bool more = false;
        require(store.visit_snapshot_after(snapshot, {}, 2, sink, nullptr, &seen, &next, &more) == Result::Ok && more);
        require(store.visit_snapshot_after(snapshot, next, 2, sink, nullptr, &seen, &next, &more) == Result::Ok && !more);
        require(counted.reads - initial_reads == 4 && seen == std::vector<uint64_t>({1, 2, 3, 4}));
    }
    for (const size_t offset : {size_t{0}, kDataOffset, kPartitionSize - 1}) {
        MemoryStorage unknown;
        const uint8_t marker = 0x42;
        require(unknown.write(offset, &marker, sizeof(marker)) == Result::Ok);
        Store protected_store(unknown);
        require(protected_store.initialize() == Result::Corrupt);
        uint8_t retained = 0;
        require(unknown.read(offset, &retained, sizeof(retained)) == Result::Ok && retained == marker);
    }
    MemoryStorage flash;
    Store store(flash);
    require(store.initialize() == Result::Ok);
    Cursor tail;
    require(store.tail_cursor(&tail) == Result::Ok && tail.epoch == 0 && tail.sequence == 0);
    Cursor first_id, last_id;
    require(store.retained_bounds(&first_id, &last_id) == Result::Ok && first_id.sequence == 0 && last_id.sequence == 0);
    Record event;
    event.bytes[32] = 42;
    require(store.append(&event) == Result::Ok);
    require(store.tail_cursor(&tail) == Result::Ok && tail.epoch == event.id.epoch && tail.sequence == event.id.sequence);
    require(store.retained_bounds(&first_id, &last_id) == Result::Ok && first_id.sequence == event.id.sequence && last_id.sequence == event.id.sequence);
    TailOnlyStore bounded_store;
    Publisher<Record, TailOnlyStore, Page, Cursor, Result> bounded_publisher(bounded_store, 1);
    auto bounded_subscriber = std::make_shared<Observer>();
    require(bounded_publisher.subscribe_current(bounded_subscriber) == StreamResult::Ok);
    Store restarted(flash);
    require(restarted.initialize() == Result::Ok);
    Page page;
    require(restarted.read_after({}, 1, &page) == Result::Ok);
    require(page.events.size() == 1 && page.events[0].bytes[32] == 42);
    require(page.events[0].id.epoch == 1 && page.events[0].id.sequence == 1);

    auto subscriber = std::make_shared<Observer>();
    TestPublisher publisher(restarted, 2);
    require(publisher.subscribe_after(subscriber, page.next_after, &page) == StreamResult::Ok);
    require(page.events.empty());
    event.bytes[32] = 43;
    require(publisher.publish(event));
    require(publisher.drain(1) == 1);
    require(subscriber->seen.size() == 1 && subscriber->seen[0] > 1);
    publisher.unsubscribe(subscriber);

    event.bytes[32] = 44;
    std::vector<std::thread> writers;
    for (int index = 0; index < 8; ++index) writers.emplace_back([&] {
        Record candidate = event;
        bool inserted = false;
        require(restarted.append_once(&candidate, same_key, &inserted) == Result::Ok);
    });
    for (auto& writer : writers) writer.join();
    require(restarted.read_after({}, 10, &page) == Result::Ok);
    require(page.events.size() == 3);

    ChangingStorage unstable;
    Store checked(unstable);
    require(checked.initialize() == Result::Ok);
    Record first;
    first.bytes[32] = 7;
    require(checked.append(&first) == Result::Ok);
    unstable.enabled = true;
    Record next;
    next.bytes[32] = 8;
    bool inserted = false;
    require(checked.append_once(&next, same_key, &inserted) == Result::Corrupt && !inserted);
}
