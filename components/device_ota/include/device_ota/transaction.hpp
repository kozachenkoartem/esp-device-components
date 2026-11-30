#pragma once

#include <cstddef>
#include <cstdint>

namespace device_ota {

enum class OtaSelectionPreparation { Ready, Failed, RestartRequired };

class OtaTarget {
public:
    virtual ~OtaTarget() = default;
    virtual bool begin(size_t size) = 0;
    virtual bool write(const void* data, size_t size) = 0;
    virtual bool finish() = 0;
    virtual size_t image_size() const = 0;
    virtual void reject_image() = 0;
    virtual void abort() = 0;
    virtual OtaSelectionPreparation prepare_selection() = 0;
    virtual bool select() = 0;
};

enum class OtaTransactionResult { Ok, Invalid, Failed, RestartRequired, RestartRequiredUncertain };

class OtaTransaction {
public:
    explicit OtaTransaction(OtaTarget& target, size_t maximum_size) : target_(target), maximum_size_(maximum_size) {}
    ~OtaTransaction();
    OtaTransaction(const OtaTransaction&) = delete;
    OtaTransaction& operator=(const OtaTransaction&) = delete;

    OtaTransactionResult begin(size_t size);
    OtaTransactionResult write(const void* data, size_t size);
    OtaTransactionResult finish();
    size_t received() const { return received_; }

private:
    enum class State { Initial, Writing, Finished };
    OtaTarget& target_;
    size_t maximum_size_;
    State state_ = State::Initial;
    size_t expected_ = 0;
    size_t received_ = 0;
};

}
