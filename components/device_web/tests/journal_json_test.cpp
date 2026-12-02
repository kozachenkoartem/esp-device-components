#include "device_web/journal.hpp"
#include <cJSON.h>
#include <cstdlib>

namespace {
void require(bool value) { if (!value) std::abort(); }
}

int main()
{
    device_web::JournalPage page;
    device_web::JournalRecord known;
    known.cursor = {1, 7};
    known.event_code = 0x8001;
    known.slot = 0;
    known.subject = "\"<img src=x onerror=alert(1)>\n\\";
    page.events.push_back(known);
    auto unknown = known;
    unknown.cursor.sequence = 8;
    unknown.event_code = 0xeeee;
    unknown.subject = "sensitive-unknown-subject";
    unknown.ota_attempt_id = 123;
    unknown.ota_image_size = 2048;
    page.events.push_back(unknown);
    auto invalid_utf8 = known;
    invalid_utf8.cursor.sequence = 9;
    invalid_utf8.subject = std::string("\xff", 1);
    page.events.push_back(invalid_utf8);
    page.next = unknown.cursor;
    page.has_more = true;
    const auto json = device_web::journal_json(page, {0x8001});
    cJSON* root = cJSON_Parse(json.c_str());
    require(root != nullptr);
    cJSON* events = cJSON_GetObjectItemCaseSensitive(root, "events");
    require(cJSON_IsArray(events) && cJSON_GetArraySize(events) == 3);
    cJSON* first = cJSON_GetArrayItem(events, 0);
    cJSON* subject = cJSON_GetObjectItemCaseSensitive(first, "subject");
    require(cJSON_IsString(subject) && known.subject == subject->valuestring);
    require(cJSON_IsNumber(cJSON_GetObjectItemCaseSensitive(first, "slot")) &&
            cJSON_GetObjectItemCaseSensitive(first, "slot")->valueint == 0);
    require(!cJSON_GetObjectItemCaseSensitive(cJSON_GetArrayItem(events, 1), "subject"));
    require(!cJSON_GetObjectItemCaseSensitive(cJSON_GetArrayItem(events, 1), "slot"));
    require(!cJSON_GetObjectItemCaseSensitive(cJSON_GetArrayItem(events, 1), "ota_attempt_id"));
    require(!cJSON_GetObjectItemCaseSensitive(cJSON_GetArrayItem(events, 2), "subject"));
    require(json.find("sensitive-unknown-subject") == std::string::npos);
    cJSON_Delete(root);
    device_web::JournalPage ota;
    auto ota_event = unknown;
    ota_event.event_code = 0x0202;
    ota.events.push_back(ota_event);
    root = cJSON_Parse(device_web::journal_json(ota, {}).c_str());
    require(root != nullptr);
    first = cJSON_GetArrayItem(cJSON_GetObjectItemCaseSensitive(root, "events"), 0);
    require(cJSON_IsString(cJSON_GetObjectItemCaseSensitive(first, "ota_attempt_id")) &&
            std::string(cJSON_GetObjectItemCaseSensitive(first, "ota_attempt_id")->valuestring) == "123");
    require(cJSON_IsNumber(cJSON_GetObjectItemCaseSensitive(first, "ota_image_size")) &&
            cJSON_GetObjectItemCaseSensitive(first, "ota_image_size")->valueint == 2048);
    cJSON_Delete(root);
    for (const auto& text : {std::string("\xc0\x80", 2), std::string("\xed\xa0\x80", 3),
                             std::string("\xf4\x90\x80\x80", 4), std::string("\xe2\x82", 2),
                             std::string(129, 'x')}) {
        device_web::JournalPage invalid;
        auto event = known;
        event.subject = text;
        invalid.events.push_back(event);
        require(device_web::journal_json(invalid, {0x8001}).find("\"subject\"") == std::string::npos);
    }
    known.subject = "Калитка";
    device_web::JournalPage unicode;
    unicode.events.push_back(known);
    root = cJSON_Parse(device_web::journal_json(unicode, {0x8001}).c_str());
    require(root != nullptr);
    subject = cJSON_GetObjectItemCaseSensitive(cJSON_GetArrayItem(cJSON_GetObjectItemCaseSensitive(root, "events"), 0), "subject");
    require(cJSON_IsString(subject) && known.subject == subject->valuestring);
    cJSON_Delete(root);
}
