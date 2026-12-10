#include "availability.hpp"

#include <cassert>
#include <vector>

struct FakeClient {
    device_mqtt::Diagnostics state;
    device_mqtt::Completion outcome = device_mqtt::Completion::Pending;
    device_mqtt::PublishResult result = device_mqtt::PublishResult::Accepted;
    std::vector<device_mqtt::PublishRequest> requests;
    device_mqtt::Diagnostics diagnostics() const { return state; }
    device_mqtt::Completion consume_completion(uint32_t) { return outcome; }
    device_mqtt::PublishResult publish(const device_mqtt::PublishRequest& request) {
        requests.push_back(request);
        outcome = device_mqtt::Completion::Pending;
        return result;
    }
};

int main()
{
    managed_example::Availability availability;
    FakeClient client;
    client.state.connected = true;
    client.state.connection_generation = 1;
    availability.poll(client, "home/device/availability", 0);
    assert(client.requests.size() == 1 && client.requests[0].correlation != 0);
    assert(client.requests[0].topic == "home/device/availability" &&
           client.requests[0].payload == "{\"status\":\"online\"}" &&
           client.requests[0].retain && client.requests[0].qos == 1);
    availability.poll(client, "home/device/availability", 1);
    assert(client.requests.size() == 1);
    client.outcome = device_mqtt::Completion::Dropped;
    availability.poll(client, "home/device/availability", 2);
    availability.poll(client, "home/device/availability", 5001);
    assert(client.requests.size() == 1);
    availability.poll(client, "home/device/availability", 5002);
    assert(client.requests.size() == 2 && client.requests[0].correlation != client.requests[1].correlation);
    client.outcome = device_mqtt::Completion::Delivered;
    availability.poll(client, "home/device/availability", 5003);
    availability.poll(client, "home/device/availability", 6000);
    assert(client.requests.size() == 2);
    client.state.connection_generation = 2;
    availability.poll(client, "home/device/availability", 6001);
    assert(client.requests.size() == 3);
    client.state.connected = false;
    client.outcome = device_mqtt::Completion::Delivered;
    availability.poll(client, "home/device/availability", 6002);
    client.state.connected = true;
    client.state.connection_generation = 3;
    availability.poll(client, "home/device/availability", 11002);
    assert(client.requests.size() == 4);
}
