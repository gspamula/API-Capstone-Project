/**
* main.cpp
 * Main entry point for the whole project.
 *
 * FlintK12 session used:
 * https://app.flintk12.com/chats/a0cbf0b8-8c82-49d0-8272-81cee1cb64ac
 *
 * Author: Ganapathi Pamula
 * Date: May 7
 * Capstone Project
 */

#include <algorithm>
#include <chrono>
#include <clocale>
#include <cctype>
#include <curl/curl.h>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <limits>
#include <map>
#include <nlohmann/json.hpp>
#include <queue>
#include <set>
#include <stdexcept>
#include <string>
#include <thread>
#include <unordered_map>
#include <vector>

using namespace std;
using json = nlohmann::json;

// live Hokkaido Shinkansen status API
const string API_URL = "https://www3.jrhokkaido.co.jp/webunkou/json/senku/senku_24.json";

// Hokkaido Shinkansen route stations, in route order
const vector<string> STATIONS = {
        "Shin-Aomori",
        "Okutsugaru-Imabetsu",
        "Kikonai",
        "Shin-Hakodate-Hokuto"
};

// this struct stores one parsed event from the live API
struct ShinkansenEvent {
    string eventId;
    string trainName;
    int serviceType;
    int stationIndex;
    int delayMinutes;
    int statusCode;
    string statusText;
    string summary;
    string updated;
};

// used by the priority queue
// higher status codes mean more serious events
struct WorstStatusFirst {
    bool operator()(const ShinkansenEvent& a, const ShinkansenEvent& b) const {
        if (a.statusCode != b.statusCode) {
            return a.statusCode < b.statusCode;
        }

        if (a.delayMinutes != b.delayMinutes) {
            return a.delayMinutes < b.delayMinutes;
        }

        return a.eventId > b.eventId;
    }
};

// segment tree lets us do fast max queries over station ranges
class SegmentTree {
private:
    vector<int> tree;
    int n;

    void buildHelper(const vector<int>& values, int node, int left, int right) {
        if (left == right) {
            tree[node] = values[left];
            return;
        }

        int mid = (left + right) / 2;

        buildHelper(values, node * 2, left, mid);
        buildHelper(values, node * 2 + 1, mid + 1, right);

        tree[node] = max(tree[node * 2], tree[node * 2 + 1]);
    }

    int queryHelper(int node, int left, int right, int qLeft, int qRight) const {
        if (qRight < left || right < qLeft) {
            return 0;
        }

        if (qLeft <= left && right <= qRight) {
            return tree[node];
        }

        int mid = (left + right) / 2;

        int leftAnswer = queryHelper(node * 2, left, mid, qLeft, qRight);
        int rightAnswer = queryHelper(node * 2 + 1, mid + 1, right, qLeft, qRight);

        return max(leftAnswer, rightAnswer);
    }

public:
    SegmentTree() {
        n = 0;
    }

    void build(const vector<int>& values) {
        n = static_cast<int>(values.size());

        if (n == 0) {
            tree.clear();
            return;
        }

        tree.assign(4 * n, 0);
        buildHelper(values, 1, 0, n - 1);
    }

    int rangeMax(int left, int right) const {
        if (n == 0) {
            return 0;
        }

        left = max(left, 0);
        right = min(right, n - 1);

        if (left > right) {
            return 0;
        }

        return queryHelper(1, 0, n - 1, left, right);
    }
};

// graph models the stations as vertices and the route as edges
class Graph {
private:
    vector<vector<pair<int, int>>> adj;

public:
    Graph(int size = 0) {
        adj.resize(size);
    }

    void addEdge(int from, int to, int weight) {
        if (from < 0 || to < 0) {
            return;
        }

        if (from >= static_cast<int>(adj.size()) || to >= static_cast<int>(adj.size())) {
            return;
        }

        adj[from].push_back({to, weight});
        adj[to].push_back({from, weight});
    }

    // BFS is used to show the station route in normal demo mode
    vector<int> bfs(int start) const {
        vector<int> order;

        if (start < 0 || start >= static_cast<int>(adj.size())) {
            return order;
        }

        vector<bool> visited(adj.size(), false);
        queue<int> q;

        visited[start] = true;
        q.push(start);

        while (!q.empty()) {
            int current = q.front();
            q.pop();

            order.push_back(current);

            for (const auto& edge : adj[current]) {
                int next = edge.first;

                if (!visited[next]) {
                    visited[next] = true;
                    q.push(next);
                }
            }
        }

        return order;
    }

    // Dijkstra is kept for benchmarking against BFS
    vector<int> dijkstra(int start) const {
        const int INF = numeric_limits<int>::max() / 4;

        vector<int> dist(adj.size(), INF);

        if (start < 0 || start >= static_cast<int>(adj.size())) {
            return dist;
        }

        priority_queue<pair<int, int>, vector<pair<int, int>>, greater<pair<int, int>>> pq;

        dist[start] = 0;
        pq.push({0, start});

        while (!pq.empty()) {
            int currentDist = pq.top().first;
            int current = pq.top().second;
            pq.pop();

            if (currentDist != dist[current]) {
                continue;
            }

            for (const auto& edge : adj[current]) {
                int next = edge.first;
                int weight = edge.second;

                if (currentDist + weight < dist[next]) {
                    dist[next] = currentDist + weight;
                    pq.push({dist[next], next});
                }
            }
        }

        return dist;
    }
};

// libcurl writes the response into a string using this callback
size_t writeCallback(void* contents, size_t size, size_t nmemb, void* userPointer) {
    size_t totalSize = size * nmemb;
    string* output = static_cast<string*>(userPointer);
    output->append(static_cast<char*>(contents), totalSize);
    return totalSize;
}

// grabs the live JSON text from the API
string fetchLiveApiData() {
    CURL* curl = curl_easy_init();

    if (curl == nullptr) {
        throw runtime_error("Could not initialize curl.");
    }

    string response;

    curl_easy_setopt(curl, CURLOPT_URL, API_URL.c_str());
    curl_easy_setopt(curl, CURLOPT_WRITEFUNCTION, writeCallback);
    curl_easy_setopt(curl, CURLOPT_WRITEDATA, &response);
    curl_easy_setopt(curl, CURLOPT_TIMEOUT, 15L);
    curl_easy_setopt(curl, CURLOPT_FOLLOWLOCATION, 1L);

    CURLcode result = curl_easy_perform(curl);

    long statusCode = 0;
    curl_easy_getinfo(curl, CURLINFO_RESPONSE_CODE, &statusCode);

    curl_easy_cleanup(curl);

    if (result != CURLE_OK) {
        throw runtime_error("Curl request failed: " + string(curl_easy_strerror(result)));
    }

    if (statusCode < 200 || statusCode >= 300) {
        throw runtime_error("API returned HTTP status code " + to_string(statusCode));
    }

    if (response.empty()) {
        throw runtime_error("API response was empty.");
    }

    return response;
}

string lowerString(string text) {
    for (char& c : text) {
        c = static_cast<char>(tolower(static_cast<unsigned char>(c)));
    }

    return text;
}

string shorten(const string& text, int maxLength) {
    if (static_cast<int>(text.size()) <= maxLength) {
        return text;
    }

    return text.substr(0, maxLength) + "...";
}

bool containsText(const string& text, const string& pattern) {
    return text.find(pattern) != string::npos;
}

string replaceAll(string text, const string& oldText, const string& newText) {
    size_t pos = 0;

    while ((pos = text.find(oldText, pos)) != string::npos) {
        text.replace(pos, oldText.length(), newText);
        pos += newText.length();
    }

    return text;
}

// simple JST to Eastern conversion by subtracting 13 hours
// this is simple on purpose for the class project
string convertJstTimestampToEastern(string text) {
    size_t yearPos = text.find("年");
    size_t monthPos = text.find("月");
    size_t dayPos = text.find("日");
    size_t hourPos = text.find("時");
    size_t minutePos = text.find("分");

    if (yearPos == string::npos || monthPos == string::npos ||
        dayPos == string::npos || hourPos == string::npos ||
        minutePos == string::npos) {
        return "";
    }

    int year;
    int month;
    int day;
    int hour;
    int minute;

    try {
        year = stoi(text.substr(0, yearPos));
        month = stoi(text.substr(yearPos + string("年").size(), monthPos - (yearPos + string("年").size())));
        day = stoi(text.substr(monthPos + string("月").size(), dayPos - (monthPos + string("月").size())));
        hour = stoi(text.substr(dayPos + string("日").size(), hourPos - (dayPos + string("日").size())));
        minute = stoi(text.substr(hourPos + string("時").size(), minutePos - (hourPos + string("時").size())));
    } catch (...) {
        return "";
    }

    hour -= 13;

    if (hour < 0) {
        hour += 24;
        day -= 1;
    }

    string amPm = "AM";
    int displayHour = hour;

    if (displayHour >= 12) {
        amPm = "PM";
    }

    displayHour = displayHour % 12;

    if (displayHour == 0) {
        displayHour = 12;
    }

    string minuteText;

    if (minute < 10) {
        minuteText = "0" + to_string(minute);
    } else {
        minuteText = to_string(minute);
    }

    return to_string(month) + "/" + to_string(day) + "/" + to_string(year) +
           " " + to_string(displayHour) + ":" + minuteText + " " + amPm + " Eastern";
}

// formats the original Japan timestamp into readable English
string formatJstTimestampForDisplay(string text) {
    size_t yearPos = text.find("年");
    size_t monthPos = text.find("月");
    size_t dayPos = text.find("日");
    size_t hourPos = text.find("時");
    size_t minutePos = text.find("分");

    if (yearPos == string::npos || monthPos == string::npos ||
        dayPos == string::npos || hourPos == string::npos ||
        minutePos == string::npos) {
        return "";
    }

    int year;
    int month;
    int day;
    int hour;
    int minute;

    try {
        year = stoi(text.substr(0, yearPos));
        month = stoi(text.substr(yearPos + string("年").size(), monthPos - (yearPos + string("年").size())));
        day = stoi(text.substr(monthPos + string("月").size(), dayPos - (monthPos + string("月").size())));
        hour = stoi(text.substr(dayPos + string("日").size(), hourPos - (dayPos + string("日").size())));
        minute = stoi(text.substr(hourPos + string("時").size(), minutePos - (hourPos + string("時").size())));
    } catch (...) {
        return "";
    }

    string amPm = "AM";
    int displayHour = hour;

    if (displayHour >= 12) {
        amPm = "PM";
    }

    displayHour = displayHour % 12;

    if (displayHour == 0) {
        displayHour = 12;
    }

    string minuteText;

    if (minute < 10) {
        minuteText = "0" + to_string(minute);
    } else {
        minuteText = to_string(minute);
    }

    return to_string(month) + "/" + to_string(day) + "/" + to_string(year) +
           " " + to_string(displayHour) + ":" + minuteText + " " + amPm + " Japan Time";
}

// this makes the update-time output readable instead of showing raw Japanese text
string formatTimeForDisplay(string text) {
    string japanTime = formatJstTimestampForDisplay(text);
    string easternTime = convertJstTimestampToEastern(text);

    if (!japanTime.empty() && !easternTime.empty()) {
        return japanTime + " | " + easternTime + " Time";
    }

    if (!easternTime.empty()) {
        return easternTime + " Time";
    }

    if (text.empty()) {
        return "Live API snapshot";
    }

    return text;
}

// small hard-coded translation layer for the phrases this API actually returns
string translateJapaneseSummary(string text) {
    string easternTime = convertJstTimestampToEastern(text);

    text = replaceAll(text, "現在、遅れに関する情報はありません。",
                      "Currently, there is no delay information.");

    text = replaceAll(text, "現在、遅れに関する情報はありません",
                      "Currently, there is no delay information.");

    text = replaceAll(text, "現在、運休に関する情報はありません。",
                      "Currently, there is no cancellation information.");

    text = replaceAll(text, "現在、運休に関する情報はありません",
                      "Currently, there is no cancellation information.");

    text = replaceAll(text, "現在、運転見合わせに関する情報はありません。",
                      "Currently, there is no suspension information.");

    text = replaceAll(text, "現在、運転見合わせに関する情報はありません",
                      "Currently, there is no suspension information.");

    text = replaceAll(text, "北海道新幹線", "Hokkaido Shinkansen");
    text = replaceAll(text, "新青森", "Shin-Aomori");
    text = replaceAll(text, "奥津軽いまべつ", "Okutsugaru-Imabetsu");
    text = replaceAll(text, "木古内", "Kikonai");
    text = replaceAll(text, "新函館北斗", "Shin-Hakodate-Hokuto");

    text = replaceAll(text, "遅れ", "delay");
    text = replaceAll(text, "運休", "cancellation");
    text = replaceAll(text, "運転見合わせ", "suspension");
    text = replaceAll(text, "平常運転", "normal operation");

    if (!easternTime.empty()) {
        text += " | Eastern time: " + easternTime;
    }

    return text;
}

int firstNumberInText(const string& text) {
    string digits;

    for (char c : text) {
        if (isdigit(static_cast<unsigned char>(c))) {
            digits += c;
        } else if (!digits.empty()) {
            break;
        }
    }

    if (digits.empty()) {
        return -1;
    }

    try {
        return stoi(digits);
    } catch (...) {
        return -1;
    }
}

// converts service names into simple integer codes
int serviceTypeFromText(const string& text) {
    string lowered = lowerString(text);

    if (containsText(text, "はやぶさ") || containsText(lowered, "hayabusa")) {
        return 0;
    }

    if (containsText(text, "はやて") || containsText(lowered, "hayate")) {
        return 1;
    }

    if (containsText(text, "北海道新幹線") || containsText(lowered, "hokkaido shinkansen")) {
        return 2;
    }

    return 2;
}

string serviceTypeName(int type) {
    if (type == 0) {
        return "Hayabusa";
    }

    if (type == 1) {
        return "Hayate";
    }

    if (type == 2) {
        return "Hokkaido Shinkansen";
    }

    return "Unknown";
}

// converts status text into a numeric severity code
// normal = 0, delayed = 1, cancelled = 2, suspended = 3
int statusCodeFromText(const string& text) {
    string lowered = lowerString(text);

    if (containsText(text, "遅れに関する情報はありません") ||
        containsText(lowered, "no delay information")) {
        return 0;
    }

    if (containsText(text, "運休に関する情報はありません") ||
        containsText(lowered, "no cancellation information")) {
        return 0;
    }

    if (containsText(text, "運転見合わせに関する情報はありません") ||
        containsText(lowered, "no suspension information")) {
        return 0;
    }

    if (containsText(text, "運転見合わせ") ||
        containsText(text, "見合わせ") ||
        containsText(lowered, "suspended") ||
        containsText(lowered, "stopped")) {
        return 3;
    }

    if (containsText(text, "運休") ||
        containsText(lowered, "cancel")) {
        return 2;
    }

    if (containsText(text, "遅") ||
        containsText(lowered, "delay")) {
        return 1;
    }

    return 0;
}

string statusName(int statusCode) {
    if (statusCode == 3) {
        return "Suspended";
    }

    if (statusCode == 2) {
        return "Cancelled";
    }

    if (statusCode == 1) {
        return "Delayed";
    }

    return "Normal";
}

// checks whether the summary mentions one of the route stations
int stationIndexFromText(const string& text) {
    vector<string> japaneseStations = {
            "新青森",
            "奥津軽いまべつ",
            "木古内",
            "新函館北斗"
    };

    for (int i = 0; i < static_cast<int>(STATIONS.size()); i++) {
        if (containsText(text, STATIONS[i]) || containsText(text, japaneseStations[i])) {
            return i;
        }
    }

    return -1;
}

// safely gets a string from a JSON object, trying several possible field names
string getJsonString(const json& obj, const vector<string>& keys, const string& fallback = "") {
    for (const string& key : keys) {
        if (!obj.contains(key) || obj[key].is_null()) {
            continue;
        }

        if (obj[key].is_string()) {
            return obj[key].get<string>();
        }

        if (obj[key].is_number_integer()) {
            return to_string(obj[key].get<int>());
        }

        if (obj[key].is_number_float()) {
            return to_string(obj[key].get<double>());
        }
    }

    return fallback;
}

// safely gets an int from a JSON object, trying several possible field names
int getJsonInt(const json& obj, const vector<string>& keys, int fallback = 0) {
    for (const string& key : keys) {
        if (!obj.contains(key) || obj[key].is_null()) {
            continue;
        }

        if (obj[key].is_number_integer()) {
            return obj[key].get<int>();
        }

        if (obj[key].is_number_float()) {
            return static_cast<int>(obj[key].get<double>());
        }

        if (obj[key].is_string()) {
            int number = firstNumberInText(obj[key].get<string>());

            if (number != -1) {
                return number;
            }
        }
    }

    return fallback;
}

// pulls text values out of the JSON so the parser works even if the API nesting changes
void collectStrings(const json& value, vector<string>& strings) {
    if (strings.size() > 200) {
        return;
    }

    if (value.is_string()) {
        string text = value.get<string>();

        if (!text.empty()) {
            strings.push_back(text);
        }

        return;
    }

    if (value.is_array()) {
        for (const auto& item : value) {
            collectStrings(item, strings);
        }

        return;
    }

    if (value.is_object()) {
        for (auto it = value.begin(); it != value.end(); ++it) {
            collectStrings(it.value(), strings);
        }
    }
}

// joins a few text fields into one readable summary
string combineStrings(const vector<string>& strings, int maxCount) {
    string result;

    for (int i = 0; i < static_cast<int>(strings.size()) && i < maxCount; i++) {
        if (!result.empty()) {
            result += " | ";
        }

        result += strings[i];
    }

    if (result.empty()) {
        return "No text summary available";
    }

    return shorten(result, 180);
}

// filters JSON objects so we only process objects that look relevant to status info
bool objectLooksRelevant(const json& obj) {
    if (!obj.is_object()) {
        return false;
    }

    vector<string> strings;
    collectStrings(obj, strings);

    string joined;

    for (const string& text : strings) {
        joined += text + " ";
    }

    string lowered = lowerString(joined);

    if (containsText(joined, "北海道新幹線") ||
        containsText(joined, "新幹線") ||
        containsText(joined, "はやぶさ") ||
        containsText(joined, "はやて") ||
        containsText(lowered, "shinkansen") ||
        containsText(lowered, "hayabusa") ||
        containsText(lowered, "hayate") ||
        containsText(joined, "遅") ||
        containsText(joined, "運休") ||
        containsText(joined, "見合わせ") ||
        containsText(lowered, "delay") ||
        containsText(lowered, "cancel") ||
        containsText(lowered, "suspend")) {
        return true;
    }

    for (auto it = obj.begin(); it != obj.end(); ++it) {
        string key = lowerString(it.key());

        if (containsText(key, "train") ||
            containsText(key, "status") ||
            containsText(key, "delay") ||
            containsText(key, "cancel") ||
            containsText(key, "message") ||
            containsText(key, "text") ||
            containsText(key, "name") ||
            containsText(key, "info")) {
            return true;
        }
    }

    return false;
}

// recursively collects the relevant JSON objects
void collectRelevantObjects(const json& value, vector<json>& objects) {
    if (objects.size() > 50) {
        return;
    }

    if (value.is_object()) {
        if (objectLooksRelevant(value)) {
            objects.push_back(value);
        }

        for (auto it = value.begin(); it != value.end(); ++it) {
            collectRelevantObjects(it.value(), objects);
        }

        return;
    }

    if (value.is_array()) {
        for (const auto& item : value) {
            collectRelevantObjects(item, objects);
        }
    }
}

// turns one relevant JSON object into a ShinkansenEvent
ShinkansenEvent eventFromObject(const json& obj, int index) {
    vector<string> strings;
    collectStrings(obj, strings);

    string rawSummary = combineStrings(strings, 8);
    string summary = translateJapaneseSummary(rawSummary);

    string trainName = getJsonString(
            obj,
            {"trainName", "train", "name", "title"},
            ""
    );

    if (trainName.empty()) {
        if (containsText(rawSummary, "はやぶさ") || containsText(lowerString(rawSummary), "hayabusa")) {
            trainName = "Hayabusa";
        } else if (containsText(rawSummary, "はやて") || containsText(lowerString(rawSummary), "hayate")) {
            trainName = "Hayate";
        } else {
            trainName = "Line Status";
        }
    }

    string statusText = getJsonString(
            obj,
            {"status", "statusText", "state", "message", "text", "info", "summary", "content"},
            summary
    );

    int statusCode = statusCodeFromText(rawSummary + " " + statusText);

    int delayMinutes = getJsonInt(
            obj,
            {"delayMinutes", "delay", "late", "delay_min", "minutes"},
            0
    );

    int stationIndex = stationIndexFromText(rawSummary);

    // if the API gives line-level status instead of a specific station, use a simple fallback
    if (stationIndex == -1) {
        stationIndex = index % static_cast<int>(STATIONS.size());
    }

    string updated = getJsonString(
            obj,
            {"update", "updated", "timestamp", "time", "date", "lastUpdate"},
            "Live API snapshot"
    );

    updated = formatTimeForDisplay(updated);

    ShinkansenEvent event;

    event.eventId = "EVENT_" + to_string(index + 1);
    event.trainName = trainName;
    event.serviceType = serviceTypeFromText(rawSummary + " " + trainName);
    event.stationIndex = stationIndex;
    event.delayMinutes = delayMinutes;
    event.statusCode = statusCode;
    event.statusText = statusName(statusCode);
    event.summary = summary;
    event.updated = updated;

    return event;
}

// main JSON parser
// creates at least one event even when the API only gives line-level status
vector<ShinkansenEvent> parseEvents(const string& rawJson, string& updateTime, int& rawObjectCount) {
    json parsed = json::parse(rawJson);

    updateTime = getJsonString(
            parsed,
            {"update", "updated", "timestamp", "time", "date", "lastUpdate"},
            "Live API snapshot"
    );

    updateTime = formatTimeForDisplay(updateTime);

    vector<json> objects;
    collectRelevantObjects(parsed, objects);

    rawObjectCount = static_cast<int>(objects.size());

    vector<ShinkansenEvent> events;
    set<string> seenSummaries;

    for (int i = 0; i < static_cast<int>(objects.size()); i++) {
        ShinkansenEvent event = eventFromObject(objects[i], i);

        string dedupeKey = event.trainName + "|" + event.summary;

        if (seenSummaries.count(dedupeKey) == 0) {
            seenSummaries.insert(dedupeKey);
            events.push_back(event);
        }
    }

    if (events.empty()) {
        vector<string> strings;
        collectStrings(parsed, strings);

        string rawSummary = combineStrings(strings, 12);
        string summary = translateJapaneseSummary(rawSummary);

        ShinkansenEvent fallbackEvent;

        fallbackEvent.eventId = "LINE_STATUS";
        fallbackEvent.trainName = "Hokkaido Shinkansen";
        fallbackEvent.serviceType = serviceTypeFromText(rawSummary);
        fallbackEvent.stationIndex = 0;
        fallbackEvent.delayMinutes = 0;
        fallbackEvent.statusCode = statusCodeFromText(rawSummary);
        fallbackEvent.statusText = statusName(fallbackEvent.statusCode);
        fallbackEvent.summary = summary;
        fallbackEvent.updated = updateTime;

        events.push_back(fallbackEvent);
    }

    return events;
}

// builds the priority queue for top-priority status events
priority_queue<ShinkansenEvent, vector<ShinkansenEvent>, WorstStatusFirst>
buildPriorityQueue(const vector<ShinkansenEvent>& events) {
    priority_queue<ShinkansenEvent, vector<ShinkansenEvent>, WorstStatusFirst> pq;

    for (const ShinkansenEvent& event : events) {
        pq.push(event);
    }

    return pq;
}

// builds a hash map for fast event lookup
unordered_map<string, ShinkansenEvent> buildHashMap(const vector<ShinkansenEvent>& events) {
    unordered_map<string, ShinkansenEvent> table;

    for (const ShinkansenEvent& event : events) {
        table[event.eventId] = event;
    }

    return table;
}

// converts event status into one score per station
vector<int> buildStationScoreArray(const vector<ShinkansenEvent>& events) {
    vector<int> maxScoreByStation(STATIONS.size(), 0);

    for (const ShinkansenEvent& event : events) {
        if (event.stationIndex >= 0 && event.stationIndex < static_cast<int>(STATIONS.size())) {
            int score = event.statusCode * 100 + event.delayMinutes;

            maxScoreByStation[event.stationIndex] =
                    max(maxScoreByStation[event.stationIndex], score);
        }
    }

    return maxScoreByStation;
}

// builds the route graph from the station list
Graph buildGraph(const vector<int>& stationScores) {
    Graph graph(static_cast<int>(STATIONS.size()));

    for (int i = 0; i + 1 < static_cast<int>(STATIONS.size()); i++) {
        int weight = 1 + stationScores[i + 1];
        graph.addEdge(i, i + 1, weight);
    }

    return graph;
}

void printEventTable(const vector<ShinkansenEvent>& events) {
    cout << left
         << setw(12) << "ID"
         << setw(24) << "Train/Line"
         << setw(22) << "Service"
         << setw(14) << "Status"
         << setw(10) << "Delay"
         << setw(24) << "Station"
         << setw(20) << "Updated"
         << endl;

    cout << string(108, '-') << endl;

    for (const ShinkansenEvent& event : events) {
        string station = "Unknown";

        if (event.stationIndex >= 0 && event.stationIndex < static_cast<int>(STATIONS.size())) {
            station = STATIONS[event.stationIndex];
        }

        cout << left
             << setw(12) << event.eventId
             << setw(24) << shorten(event.trainName, 22)
             << setw(22) << serviceTypeName(event.serviceType)
             << setw(14) << event.statusText
             << setw(10) << (to_string(event.delayMinutes) + " min")
             << setw(24) << station
             << setw(20) << shorten(event.updated, 18)
             << endl;
    }
}

// short live demo of the four data structures
void showDataStructureResults(const vector<ShinkansenEvent>& events) {
    cout << "\nDATA STRUCTURE DEMO\n";
    cout << string(70, '=') << endl;

    auto pq = buildPriorityQueue(events);

    cout << "\nPriority Queue: most serious status/delay event\n";

    if (!pq.empty()) {
        ShinkansenEvent event = pq.top();

        cout << event.eventId
             << " | " << event.trainName
             << " | " << event.statusText
             << " | delay: " << event.delayMinutes << " min"
             << " | station: " << STATIONS[event.stationIndex]
             << endl;
    }

    auto eventMap = buildHashMap(events);

    cout << "\nHash Map: quick lookup by event ID\n";

    if (!events.empty()) {
        string sampleId = events[0].eventId;
        ShinkansenEvent found = eventMap[sampleId];

        cout << "Lookup " << sampleId << ": "
             << found.trainName
             << ", " << found.statusText
             << ", " << found.delayMinutes << " min delay"
             << endl;
    }

    vector<int> stationScores = buildStationScoreArray(events);

    SegmentTree segmentTree;
    segmentTree.build(stationScores);

    cout << "\nSegment Tree: highest status score in a station range\n";
    cout << "Score meaning: 0 = normal, 100+ = delayed, 200+ = cancelled, 300+ = suspended\n";
    cout << "Range [0, 1] max score: " << segmentTree.rangeMax(0, 1) << endl;
    cout << "Range [2, 3] max score: " << segmentTree.rangeMax(2, 3) << endl;

    Graph graph = buildGraph(stationScores);

    cout << "\nGraph BFS: Hokkaido Shinkansen station route\n";

    vector<int> bfsOrder = graph.bfs(0);

    for (int i = 0; i < static_cast<int>(bfsOrder.size()); i++) {
        cout << STATIONS[bfsOrder[i]];

        if (i + 1 < static_cast<int>(bfsOrder.size())) {
            cout << " -> ";
        }
    }

    cout << endl;
}

// expands the live data so benchmarks can test bigger input sizes
vector<ShinkansenEvent> makeBenchmarkData(const vector<ShinkansenEvent>& liveEvents, int size) {
    vector<ShinkansenEvent> data;

    if (liveEvents.empty()) {
        return data;
    }

    for (int i = 0; i < size; i++) {
        ShinkansenEvent copy = liveEvents[i % liveEvents.size()];

        copy.eventId = copy.eventId + "_" + to_string(i);
        copy.delayMinutes += i % 30;
        copy.stationIndex = i % static_cast<int>(STATIONS.size());

        data.push_back(copy);
    }

    return data;
}

template <typename Function>
double timeFunction(Function functionToRun) {
    auto start = chrono::high_resolution_clock::now();
    functionToRun();
    auto end = chrono::high_resolution_clock::now();

    chrono::duration<double, milli> elapsed = end - start;
    return elapsed.count();
}

// simple baseline for comparing against the segment tree
int linearRangeMax(const vector<int>& values, int left, int right) {
    if (values.empty()) {
        return 0;
    }

    int answer = 0;

    left = max(left, 0);
    right = min(right, static_cast<int>(values.size()) - 1);

    for (int i = left; i <= right; i++) {
        answer = max(answer, values[i]);
    }

    return answer;
}

// writes one benchmark row to the CSV file
void writeBenchmarkRow(ofstream& file,
                       const string& testName,
                       int inputSize,
                       double timeMs,
                       int operations,
                       long long estimatedAvgMemoryBytes,
                       long long estimatedPeakMemoryBytes) {
    double throughput = 0.0;
    double latencyMsPerOperation = 0.0;

    if (timeMs > 0.0) {
        throughput = operations / (timeMs / 1000.0);
        latencyMsPerOperation = timeMs / operations;
    }

    file << testName << ","
         << inputSize << ","
         << fixed << setprecision(6) << timeMs << ","
         << operations << ","
         << fixed << setprecision(8) << latencyMsPerOperation << ","
         << fixed << setprecision(2) << throughput << ","
         << estimatedAvgMemoryBytes << ","
         << estimatedPeakMemoryBytes << "\n";
}

// benchmark mode compares each data structure with a simpler alternative
void runBenchmarks(const vector<ShinkansenEvent>& liveEvents) {
    if (liveEvents.empty()) {
        cout << "No live events available, so benchmarks cannot run." << endl;
        return;
    }

    vector<int> inputSizes = {100, 1000, 5000};

    ofstream file("benchmark_results.csv");

    file << "Test,Input Size,Total Time ms,Operations,Latency ms per operation,Throughput ops per sec,Estimated Avg Memory Bytes,Estimated Peak Memory Bytes\n";

    cout << "\nBENCHMARKS\n";
    cout << string(70, '=') << endl;

    for (int inputSize : inputSizes) {
        vector<ShinkansenEvent> data = makeBenchmarkData(liveEvents, inputSize);
        long long approxMemory = static_cast<long long>(data.size() * sizeof(ShinkansenEvent));

        double pqTime = timeFunction([&]() {
            priority_queue<ShinkansenEvent, vector<ShinkansenEvent>, WorstStatusFirst> pq;

            for (const ShinkansenEvent& event : data) {
                pq.push(event);
            }

            for (int i = 0; i < 10 && !pq.empty(); i++) {
                pq.pop();
            }
        });

        double sortedVectorTime = timeFunction([&]() {
            vector<ShinkansenEvent> sorted;

            for (const ShinkansenEvent& event : data) {
                sorted.push_back(event);

                sort(sorted.begin(), sorted.end(), [](const ShinkansenEvent& a, const ShinkansenEvent& b) {
                    if (a.statusCode != b.statusCode) {
                        return a.statusCode > b.statusCode;
                    }

                    return a.delayMinutes > b.delayMinutes;
                });
            }
        });

        double hashMapTime = timeFunction([&]() {
            unordered_map<string, ShinkansenEvent> table;

            for (const ShinkansenEvent& event : data) {
                table[event.eventId] = event;
            }

            for (const ShinkansenEvent& event : data) {
                table[event.eventId].delayMinutes += 1;
            }
        });

        double mapTime = timeFunction([&]() {
            map<string, ShinkansenEvent> treeMap;

            for (const ShinkansenEvent& event : data) {
                treeMap[event.eventId] = event;
            }

            for (const ShinkansenEvent& event : data) {
                treeMap[event.eventId].delayMinutes += 1;
            }
        });

        vector<int> stationScores = buildStationScoreArray(data);

        double segmentTreeTime = timeFunction([&]() {
            SegmentTree segmentTree;
            segmentTree.build(stationScores);

            for (int i = 0; i < 100; i++) {
                int left = i % static_cast<int>(STATIONS.size());
                int right = min(static_cast<int>(STATIONS.size()) - 1, left + 2);

                segmentTree.rangeMax(left, right);
            }
        });

        double linearScanTime = timeFunction([&]() {
            for (int i = 0; i < 100; i++) {
                int left = i % static_cast<int>(STATIONS.size());
                int right = min(static_cast<int>(STATIONS.size()) - 1, left + 2);

                linearRangeMax(stationScores, left, right);
            }
        });

        Graph graph = buildGraph(stationScores);

        double bfsTime = timeFunction([&]() {
            for (int i = 0; i < 100; i++) {
                graph.bfs(0);
            }
        });

        double dijkstraTime = timeFunction([&]() {
            for (int i = 0; i < 100; i++) {
                graph.dijkstra(0);
            }
        });

        cout << "\nInput size: " << inputSize << endl;

        cout << "Priority Queue: " << pqTime << " ms" << endl;
        cout << "Sorted Vector:  " << sortedVectorTime << " ms" << endl;
        cout << "unordered_map:  " << hashMapTime << " ms" << endl;
        cout << "map:            " << mapTime << " ms" << endl;
        cout << "Segment Tree:   " << segmentTreeTime << " ms" << endl;
        cout << "Linear Scan:    " << linearScanTime << " ms" << endl;
        cout << "BFS:            " << bfsTime << " ms" << endl;
        cout << "Dijkstra:       " << dijkstraTime << " ms" << endl;

        long long estimatedPeakMemory = approxMemory * 2;
        long long stationMemory = static_cast<long long>(STATIONS.size() * sizeof(int));
        long long segmentTreePeakMemory = stationMemory * 5;

        writeBenchmarkRow(file, "Priority Queue top 10", inputSize, pqTime, inputSize + 10, approxMemory, estimatedPeakMemory);
        writeBenchmarkRow(file, "Sorted Vector top 10", inputSize, sortedVectorTime, inputSize, approxMemory, estimatedPeakMemory);
        writeBenchmarkRow(file, "unordered_map lookup update", inputSize, hashMapTime, inputSize * 2, approxMemory, estimatedPeakMemory);
        writeBenchmarkRow(file, "map lookup update", inputSize, mapTime, inputSize * 2, approxMemory, estimatedPeakMemory);
        writeBenchmarkRow(file, "Segment Tree range max", 100, segmentTreeTime, 100, stationMemory, segmentTreePeakMemory);
        writeBenchmarkRow(file, "Linear Scan range max", 100, linearScanTime, 100, stationMemory, stationMemory);
        writeBenchmarkRow(file, "Graph BFS", 100, bfsTime, 100, approxMemory, estimatedPeakMemory);
        writeBenchmarkRow(file, "Graph Dijkstra", 100, dijkstraTime, 100, approxMemory, estimatedPeakMemory);
    }

    file.close();

    cout << "\nSaved benchmark_results.csv\n";
}

// normal mode: fetch live data and show the data structure demo
void runOnce(bool benchmarkMode) {
    string rawJson = fetchLiveApiData();

    string updateTime;
    int rawObjectCount = 0;
    vector<ShinkansenEvent> events = parseEvents(rawJson, updateTime, rawObjectCount);

    cout << "\nHOKKAIDO SHINKANSEN LIVE OPERATION TRACKER\n";
    cout << string(70, '=') << endl;
    cout << "API URL: " << API_URL << endl;
    cout << "API update time: " << updateTime << endl;
    cout << "Relevant live objects found: " << rawObjectCount << endl;
    cout << "Events loaded into data structures: " << events.size() << endl;

    cout << "\nLIVE API DATA SAMPLE\n";
    cout << string(70, '=') << endl;

    vector<ShinkansenEvent> sample = events;

    if (sample.size() > 10) {
        sample.resize(10);
    }

    printEventTable(sample);

    cout << "\nFirst event summary:\n";
    cout << events[0].summary << endl;

    showDataStructureResults(events);

    if (benchmarkMode) {
        runBenchmarks(events);
    }
}

// polling mode: repeats the live fetch
void runPollingMode(int seconds, int times) {
    if (seconds < 10) {
        seconds = 10;
    }

    for (int i = 0; i < times; i++) {
        cout << "\nPOLL " << i + 1 << " OF " << times << endl;

        try {
            runOnce(false);
        } catch (const exception& e) {
            cout << "Polling error: " << e.what() << endl;
        }

        if (i + 1 < times) {
            this_thread::sleep_for(chrono::seconds(seconds));
        }
    }
}

void printUsage() {
    cout << "Usage:\n";
    cout << "./shinkansen_tracker              Fetch live API once\n";
    cout << "./shinkansen_tracker --benchmark  Fetch live API once and benchmark structures\n";
    cout << "./shinkansen_tracker --poll 30 5  Poll 5 times, every 30 seconds\n";
}

int main(int argc, char* argv[]) {
    setlocale(LC_ALL, "");
    curl_global_init(CURL_GLOBAL_DEFAULT);

    try {
        if (argc == 1) {
            runOnce(false);
        } else {
            string option = argv[1];

            if (option == "--benchmark") {
                runOnce(true);
            } else if (option == "--poll") {
                if (argc < 4) {
                    printUsage();
                    curl_global_cleanup();
                    return 1;
                }

                int seconds = stoi(argv[2]);
                int times = stoi(argv[3]);

                runPollingMode(seconds, times);
            } else {
                printUsage();
            }
        }
    } catch (const exception& e) {
        cout << "Error: " << e.what() << endl;
        curl_global_cleanup();
        return 1;
    }

    curl_global_cleanup();
    return 0;
}