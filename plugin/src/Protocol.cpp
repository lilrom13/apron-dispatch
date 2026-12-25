#include "Protocol.h"

#include <algorithm>
#include <cctype>
#include <charconv>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <ctime>
#include <locale>
#include <numeric>
#include <sstream>
#include <string_view>

namespace apron_plugin {

namespace {

constexpr double kPi = 3.14159265358979323846;
constexpr double kEarthRadiusNm = 3440.065;

double parseDouble(std::string_view sv, double fallback = 0.0) {
    while (!sv.empty() && (sv.front() == ' ' || sv.front() == '\t')) sv.remove_prefix(1);
    while (!sv.empty() && (sv.back() == ' ' || sv.back() == '\t' || sv.back() == '\r' || sv.back() == '\n')) sv.remove_suffix(1);
    if (sv.empty()) return fallback;
    double value = fallback;
#if defined(__cpp_lib_to_chars) && __cpp_lib_to_chars >= 201611L
    const auto [ptr, ec] = std::from_chars(sv.data(), sv.data() + sv.size(), value);
    if (ec == std::errc{} && ptr != sv.data() && std::isfinite(value)) return value;
    return fallback;
#else
    std::istringstream iss{std::string(sv)};
    iss.imbue(std::locale::classic());
    if ((iss >> value) && std::isfinite(value)) return value;
    return fallback;
#endif
}

std::string jsonEscape(const std::string& s) {
    std::string out;
    out.reserve(s.size() + 8);
    for (unsigned char c : s) {
        if (c == '"') out += "\\\"";
        else if (c == '\\') out += "\\\\";
        else if (c == '\n') out += "\\n";
        else if (c == '\r') out += "\\r";
        else if (c == '\t') out += "\\t";
        else if (c >= 0x20 && c < 0x7F) out.push_back(static_cast<char>(c));
    }
    return out;
}

void skipWs(const std::string& s, size_t& i) {
    while (i < s.size() && std::isspace(static_cast<unsigned char>(s[i]))) ++i;
}

bool parseJsonString(const std::string& s, size_t& i, std::string& out) {
    skipWs(s, i);
    if (i >= s.size() || s[i] != '"') return false;
    ++i;
    out.clear();
    while (i < s.size()) {
        char c = s[i++];
        if (c == '"') return true;
        if (c == '\\' && i < s.size()) {
            char e = s[i++];
            switch (e) {
                case '"': out.push_back('"'); break;
                case '\\': out.push_back('\\'); break;
                case '/': out.push_back('/'); break;
                case 'n': out.push_back(' '); break;
                case 'r': break;
                case 't': out.push_back(' '); break;
                case 'u':
                    if (i + 4 <= s.size()) {
                        unsigned int cp = 0;
                        if (std::sscanf(s.substr(i, 4).c_str(), "%4x", &cp) == 1 && cp >= 0x20 && cp < 0x7F) {
                            out.push_back(static_cast<char>(cp));
                        }
                        i += 4;
                    }
                    break;
                default: out.push_back(e); break;
            }
        } else if (static_cast<unsigned char>(c) >= 0x20) {
            out.push_back(c);
        }
    }
    return false;
}

bool skipJsonValue(const std::string& s, size_t& i);

bool parseJsonPrimitive(const std::string& s, size_t& i, std::string& token) {
    skipWs(s, i);
    const size_t start = i;
    while (i < s.size() && s[i] != ',' && s[i] != '}' && s[i] != ']' && !std::isspace(static_cast<unsigned char>(s[i]))) {
        ++i;
    }
    if (i == start) return false;
    token = s.substr(start, i - start);
    return true;
}

bool parseJsonStringArray(const std::string& s, size_t& i, std::vector<std::string>& out) {
    skipWs(s, i);
    if (i >= s.size() || s[i] != '[') return false;
    ++i;
    out.clear();
    skipWs(s, i);
    if (i < s.size() && s[i] == ']') {
        ++i;
        return true;
    }
    while (i < s.size()) {
        std::string item;
        if (parseJsonString(s, i, item)) {
            out.push_back(std::move(item));
        } else if (!skipJsonValue(s, i)) {
            return false;
        }
        skipWs(s, i);
        if (i < s.size() && s[i] == ',') {
            ++i;
            continue;
        }
        if (i < s.size() && s[i] == ']') {
            ++i;
            return true;
        }
        return false;
    }
    return false;
}

bool parseJsonNumberArray(const std::string& s, size_t& i, std::vector<double>& out) {
    skipWs(s, i);
    if (i >= s.size() || s[i] != '[') return false;
    ++i;
    out.clear();
    skipWs(s, i);
    if (i < s.size() && s[i] == ']') {
        ++i;
        return true;
    }
    while (i < s.size()) {
        std::string tok;
        if (!parseJsonPrimitive(s, i, tok)) return false;
        out.push_back(parseDouble(tok));
        skipWs(s, i);
        if (i < s.size() && s[i] == ',') {
            ++i;
            continue;
        }
        if (i < s.size() && s[i] == ']') {
            ++i;
            return true;
        }
        return false;
    }
    return false;
}

bool parseMissionItemObject(const std::string& s, size_t& i, MissionItem& out) {
    skipWs(s, i);
    if (i >= s.size() || s[i] != '{') return false;
    ++i;
    skipWs(s, i);
    if (i < s.size() && s[i] == '}') {
        ++i;
        return true;
    }
    while (i < s.size()) {
        std::string key;
        if (!parseJsonString(s, i, key)) return false;
        skipWs(s, i);
        if (i >= s.size() || s[i] != ':') return false;
        ++i;
        skipWs(s, i);
        if (i < s.size() && s[i] == '"') {
            std::string val;
            if (!parseJsonString(s, i, val)) return false;
            if (key == "id") out.id = std::move(val);
            else if (key == "label") out.label = std::move(val);
        } else {
            if (!skipJsonValue(s, i)) return false;
        }
        skipWs(s, i);
        if (i < s.size() && s[i] == ',') {
            ++i;
            continue;
        }
        if (i < s.size() && s[i] == '}') {
            ++i;
            return true;
        }
        return false;
    }
    return false;
}

bool parseMissionItemsArray(const std::string& s, size_t& i, std::vector<MissionItem>& out) {
    skipWs(s, i);
    if (i >= s.size() || s[i] != '[') return false;
    ++i;
    out.clear();
    skipWs(s, i);
    if (i < s.size() && s[i] == ']') {
        ++i;
        return true;
    }
    while (i < s.size()) {
        MissionItem item;
        if (parseMissionItemObject(s, i, item)) {
            if (!item.id.empty()) out.push_back(std::move(item));
        } else if (!skipJsonValue(s, i)) {
            return false;
        }
        skipWs(s, i);
        if (i < s.size() && s[i] == ',') {
            ++i;
            continue;
        }
        if (i < s.size() && s[i] == ']') {
            ++i;
            return true;
        }
        return false;
    }
    return false;
}

bool skipJsonValue(const std::string& s, size_t& i) {
    skipWs(s, i);
    if (i >= s.size()) return false;
    char c = s[i];
    if (c == '"') {
        std::string tmp;
        return parseJsonString(s, i, tmp);
    }
    if (c == '[') {
        ++i;
        skipWs(s, i);
        if (i < s.size() && s[i] == ']') {
            ++i;
            return true;
        }
        while (i < s.size()) {
            if (!skipJsonValue(s, i)) return false;
            skipWs(s, i);
            if (i < s.size() && s[i] == ',') {
                ++i;
                continue;
            }
            if (i < s.size() && s[i] == ']') {
                ++i;
                return true;
            }
            return false;
        }
        return false;
    }
    if (c == '{') {
        ++i;
        skipWs(s, i);
        if (i < s.size() && s[i] == '}') {
            ++i;
            return true;
        }
        while (i < s.size()) {
            std::string k;
            if (!parseJsonString(s, i, k)) return false;
            skipWs(s, i);
            if (i >= s.size() || s[i] != ':') return false;
            ++i;
            if (!skipJsonValue(s, i)) return false;
            skipWs(s, i);
            if (i < s.size() && s[i] == ',') {
                ++i;
                continue;
            }
            if (i < s.size() && s[i] == '}') {
                ++i;
                return true;
            }
            return false;
        }
        return false;
    }
    std::string tok;
    return parseJsonPrimitive(s, i, tok);
}

std::string kindToWord(const std::string& kind) {
    if (kind == "storm") return "Storm";
    if (kind == "turbulence") return "Turbulence";
    if (kind == "icing") return "Icing";
    if (kind == "airport" || kind == "airport_ceiling_vis") return "Destination";
    if (kind == "crosswind") return "Crosswind";
    if (kind == "fuel" || kind == "landing_fuel") return "Fuel";
    return kind;
}

struct FlatMessage {
    std::string type;
    int protocol = -1;
    std::string app;
    std::string status;
    std::string checkedUtc;
    std::string mission;

    // Alert / mission_started fields
    std::string id;
    int revision = 1;
    std::string level;
    std::string word;
    std::string title;
    std::vector<std::string> lines;
    std::string note;
    std::string confidence;
    double distanceNm = 0.0;
    std::string reachedUtc;
    std::string nowUtc;
    bool sound = false;
    bool voice = true;
    bool acknowledged = false;
    bool emergency = false;
    std::string reason;
    bool ok = false;
    std::string message;
    std::string name;

    // Missions list fields
    std::string selectedId;
    std::vector<MissionItem> items;

    // Aircraft config + pre-flight departure fields
    bool available = false;
    std::string missionId;
    std::string missionCode;
    std::string aircraft;
    std::string departureIcao;
    bool hasDeparturePos = false;
    double departureLat = 0.0;
    double departureLon = 0.0;
    std::string departureParking;
    bool hasDepartureParkingPos = false;
    double departureParkingLat = 0.0;
    double departureParkingLon = 0.0;
    double departureParkingHdg = 0.0;
    std::string departureUtc;
    std::string arrivalIcao;
    std::string alternateIcao;
    bool hasArrivalPos = false;
    double arrivalLat = 0.0;
    double arrivalLon = 0.0;
    std::string arrivalParking;
    bool hasArrivalParkingPos = false;
    double arrivalParkingLat = 0.0;
    double arrivalParkingLon = 0.0;
    double arrivalParkingHdg = 0.0;
    bool missionStarted = false;
    bool missionCompleted = false;
    double bowKg = 0.0;
    double payloadKg = 0.0;
    double fuelKg = 0.0;
    int fuelLbs = 0;
    int paxCount = 0;
    int baggageKg = 0;
    int cargoKg = 0;
    int plannedCruiseAltFt = 0;
    bool loadsInPounds = false;
    bool weightsInKilograms = false;
    bool hasCg = false;
    double cgArmIn = 0.0;
    double cgEnvelopePct = -1.0;
    double cgShiftM = 0.0;
    std::vector<double> stationsKg;
};

bool parseFlatJsonObject(const std::string& line, FlatMessage& out) {
    size_t i = 0;
    skipWs(line, i);
    if (i >= line.size() || line[i] != '{') return false;
    ++i;
    skipWs(line, i);
    if (i < line.size() && line[i] == '}') return true;

    while (i < line.size()) {
        std::string key;
        if (!parseJsonString(line, i, key)) return false;
        skipWs(line, i);
        if (i >= line.size() || line[i] != ':') return false;
        ++i;
        skipWs(line, i);

        if (key == "lines") {
            if (!parseJsonStringArray(line, i, out.lines)) return false;
        } else if (key == "items") {
            if (!parseMissionItemsArray(line, i, out.items)) return false;
        } else if (key == "stationsKg" || key == "stations_kg") {
            if (!parseJsonNumberArray(line, i, out.stationsKg)) return false;
        } else if (i < line.size() && line[i] == '"') {
            std::string val;
            if (!parseJsonString(line, i, val)) return false;
            if (key == "type") out.type = std::move(val);
            else if (key == "app" || key == "version") out.app = std::move(val);
            else if (key == "status" || key == "watch") out.status = std::move(val);
            else if (key == "checked_utc" || key == "checkedUtc") out.checkedUtc = std::move(val);
            else if (key == "mission") out.mission = std::move(val);
            else if (key == "id") out.id = std::move(val);
            else if (key == "level") out.level = std::move(val);
            else if (key == "word") out.word = std::move(val);
            else if (key == "kind" && out.word.empty()) out.word = kindToWord(val);
            else if (key == "title") out.title = std::move(val);
            else if (key == "note") out.note = std::move(val);
            else if (key == "confidence") out.confidence = std::move(val);
            else if (key == "reached_utc" || key == "reachedUtc") out.reachedUtc = std::move(val);
            else if (key == "nowUtc") out.nowUtc = std::move(val);
            else if (key == "reason") out.reason = std::move(val);
            else if (key == "message") out.message = std::move(val);
            else if (key == "name") out.name = std::move(val);
            else if (key == "selectedId" || key == "selected_id") out.selectedId = std::move(val);
            else if (key == "missionId" || key == "mission_id") out.missionId = std::move(val);
            else if (key == "missionCode" || key == "mission_code") out.missionCode = std::move(val);
            else if (key == "aircraft") out.aircraft = std::move(val);
            else if (key == "departureIcao") out.departureIcao = std::move(val);
            else if (key == "departureParking") out.departureParking = std::move(val);
            else if (key == "departureUtc") out.departureUtc = std::move(val);
            else if (key == "arrivalIcao") out.arrivalIcao = std::move(val);
            else if (key == "alternateIcao") out.alternateIcao = std::move(val);
            else if (key == "arrivalParking") out.arrivalParking = std::move(val);
        } else if (i < line.size() && (line[i] == '{' || line[i] == '[')) {
            if (!skipJsonValue(line, i)) return false;
        } else {
            std::string tok;
            if (!parseJsonPrimitive(line, i, tok)) return false;
            if (key == "protocol") out.protocol = std::atoi(tok.c_str());
            else if (key == "revision") out.revision = std::atoi(tok.c_str());
            else if (key == "distance_nm" || key == "distanceNm") out.distanceNm = parseDouble(tok);
            else if (key == "sound") out.sound = (tok == "true");
            else if (key == "voice") out.voice = (tok == "true");
            else if (key == "acknowledged") out.acknowledged = (tok == "true");
            else if (key == "emergency") out.emergency = (tok == "true");
            else if (key == "ok") out.ok = (tok == "true");
            else if (key == "available") out.available = (tok == "true");
            else if (key == "hasDeparturePos") out.hasDeparturePos = (tok == "true");
            else if (key == "departureLat") out.departureLat = parseDouble(tok);
            else if (key == "departureLon") out.departureLon = parseDouble(tok);
            else if (key == "hasDepartureParkingPos") out.hasDepartureParkingPos = (tok == "true");
            else if (key == "departureParkingLat") out.departureParkingLat = parseDouble(tok);
            else if (key == "departureParkingLon") out.departureParkingLon = parseDouble(tok);
            else if (key == "departureParkingHdg") out.departureParkingHdg = parseDouble(tok);
            else if (key == "hasArrivalPos") out.hasArrivalPos = (tok == "true");
            else if (key == "arrivalLat") out.arrivalLat = parseDouble(tok);
            else if (key == "arrivalLon") out.arrivalLon = parseDouble(tok);
            else if (key == "hasArrivalParkingPos") out.hasArrivalParkingPos = (tok == "true");
            else if (key == "arrivalParkingLat") out.arrivalParkingLat = parseDouble(tok);
            else if (key == "arrivalParkingLon") out.arrivalParkingLon = parseDouble(tok);
            else if (key == "arrivalParkingHdg") out.arrivalParkingHdg = parseDouble(tok);
            else if (key == "missionStarted") out.missionStarted = (tok == "true");
            else if (key == "missionCompleted") out.missionCompleted = (tok == "true");
            else if (key == "bowKg") out.bowKg = parseDouble(tok);
            else if (key == "payloadKg") out.payloadKg = parseDouble(tok);
            else if (key == "fuelKg") out.fuelKg = parseDouble(tok);
            else if (key == "fuelLbs") out.fuelLbs = std::atoi(tok.c_str());
            else if (key == "paxCount") out.paxCount = std::atoi(tok.c_str());
            else if (key == "baggageKg") out.baggageKg = std::atoi(tok.c_str());
            else if (key == "cargoKg") out.cargoKg = std::atoi(tok.c_str());
            else if (key == "plannedCruiseAltFt") out.plannedCruiseAltFt = std::atoi(tok.c_str());
            else if (key == "loadsInPounds") out.loadsInPounds = (tok == "true");
            else if (key == "weightsInKilograms") out.weightsInKilograms = (tok == "true");
            else if (key == "hasCg") out.hasCg = (tok == "true");
            else if (key == "cgArmIn") out.cgArmIn = parseDouble(tok);
            else if (key == "cgEnvelopePct") out.cgEnvelopePct = parseDouble(tok, -1.0);
            else if (key == "cgShiftM") out.cgShiftM = parseDouble(tok);
        }

        skipWs(line, i);
        if (i < line.size() && line[i] == ',') {
            ++i;
            continue;
        }
        if (i < line.size() && line[i] == '}') {
            ++i;
            return true;
        }
        return false;
    }
    return false;
}

// Howard Hinnant civil <-> days conversions (exact UTC, zero locale/TZ issues).
int64_t daysFromCivil(int y, unsigned m, unsigned d) {
    y -= (m <= 2);
    const int era = (y >= 0 ? y : y - 399) / 400;
    const unsigned yoe = static_cast<unsigned>(y - era * 400);
    const unsigned doy = (153 * (m + (m > 2 ? -3 : 9)) + 2) / 5 + d - 1;
    const unsigned doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
    return static_cast<int64_t>(era) * 146097 + static_cast<int64_t>(doe) - 719468;
}

void civilFromDays(int64_t z, int& y, unsigned& m, unsigned& d) {
    z += 719468;
    const int64_t era = (z >= 0 ? z : z - 146096) / 146097;
    const unsigned doe = static_cast<unsigned>(z - era * 146097);
    const unsigned yoe = (doe - doe / 1460 + doe / 36524 - doe / 146096) / 365;
    y = static_cast<int>(yoe) + static_cast<int>(era) * 400;
    const unsigned doy = doe - (365 * yoe + yoe / 4 - yoe / 100);
    const unsigned mp = (5 * doy + 2) / 153;
    d = doy - (153 * mp + 2) / 5 + 1;
    m = mp + (mp < 10 ? 3 : -9);
    y += (m <= 2);
}

void removeAlert(PluginLinkState& state, const std::string& id) {
    const auto it = std::find_if(state.alerts.begin(), state.alerts.end(), [&](const CockpitAlert& a) { return a.id == id; });
    if (it == state.alerts.end()) return;
    const auto index = static_cast<size_t>(it - state.alerts.begin());
    state.alerts.erase(it);
    if (index < state.currentIndex || (state.currentIndex > 0 && state.currentIndex >= state.alerts.size())) --state.currentIndex;
}

std::string buildSpeakSentence(const CockpitAlert& a, int64_t nowEpochSec) {
    std::ostringstream os;
    os << (a.level == "warning" ? "Weather warning. " : "Weather caution. ");
    os << a.title;
    if (a.reachedEpochSec > 0 && nowEpochSec > 0) {
        const int mins = std::max(0, static_cast<int>((a.reachedEpochSec - nowEpochSec + 30) / 60));
        if (mins > 0) os << ", in " << mins << " minutes";
    }
    os << ".";
    return os.str();
}

} // namespace

std::string PluginLinkState::selectedMissionLabel() const {
    for (const MissionItem& m : missions) {
        if (m.id == selectedMissionId) return m.label;
    }
    if (!missionCode.empty()) return missionCode;
    return {};
}

bool PluginLinkState::isSelectedMissionStarted() const {
    if (selectedMissionId.empty()) return false;
    return startedMissionId == selectedMissionId ||
           (aircraftConfig.missionId == selectedMissionId && aircraftConfig.missionStarted);
}

bool PluginLinkState::isSelectedMissionCompleted() const {
    if (selectedMissionId.empty()) return false;
    return completedMissionId == selectedMissionId ||
           (aircraftConfig.missionId == selectedMissionId && aircraftConfig.missionCompleted);
}

int64_t parseIsoUtcEpoch(const std::string& iso) {
    int y = 0, mo = 0, d = 0, h = 0, mi = 0, sec = 0;
    const int n = std::sscanf(iso.c_str(), "%d-%d-%dT%d:%d:%d", &y, &mo, &d, &h, &mi, &sec);
    if (n < 5 || y < 1970 || mo < 1 || mo > 12 || d < 1 || d > 31) return 0;
    const int64_t days = daysFromCivil(y, static_cast<unsigned>(mo), static_cast<unsigned>(d));
    return days * 86400LL + h * 3600LL + mi * 60LL + (n >= 6 ? sec : 0);
}

std::string formatIsoUtc(int64_t epochSec) {
    if (epochSec <= 0) return {};
    int64_t days = epochSec / 86400;
    int64_t rem = epochSec % 86400;
    if (rem < 0) {
        rem += 86400;
        --days;
    }
    int y = 1970;
    unsigned m = 1, d = 1;
    civilFromDays(days, y, m, d);
    const int hh = static_cast<int>(rem / 3600);
    const int mm = static_cast<int>((rem % 3600) / 60);
    const int ss = static_cast<int>(rem % 60);
    char buf[32];
    std::snprintf(buf, sizeof(buf), "%04d-%02u-%02uT%02d:%02d:%02dZ", y, m, d, hh, mm, ss);
    return buf;
}

std::string formatHhMmZ(int64_t epochSec) {
    if (epochSec <= 0) return "--:--Z";
    int64_t rem = epochSec % 86400;
    if (rem < 0) rem += 86400;
    const int hh = static_cast<int>(rem / 3600);
    const int mm = static_cast<int>((rem % 3600) / 60);
    char buf[16];
    std::snprintf(buf, sizeof(buf), "%02d:%02dZ", hh, mm);
    return buf;
}

ApplyResult applyServerMessage(PluginLinkState& state, const std::string& line, int64_t nowEpochSec,
                               bool lowAgl) {
    ApplyResult res;
    if (line.empty() || line.size() > kMaxLineBytes) return res;

    FlatMessage msg;
    if (!parseFlatJsonObject(line, msg)) return res;

    if (msg.type == "ping") {
        res.isPing = true;
        return res;
    }

    if (msg.type == "hello") {
        state.appVersion = msg.app;
        if (msg.protocol != kProtocolVersion) {
            state.protocolMismatch = true;
            res.openWindow = true;
        } else {
            state.protocolMismatch = false;
        }
        return res;
    }

    if (msg.type == "status") {
        state.watchStatus = msg.status;
        state.checkedUtc = msg.checkedUtc;
        state.missionCode = msg.mission;
        return res;
    }

    if (msg.type == "flight_info") {
        state.flightInfoMissionId = std::move(msg.missionId);
        state.flightInfo = std::move(msg.lines);
        return res;
    }

    if (msg.type == "checklists_clear") {
        state.checklists.clear();
        res.checklistsChanged = true;
        return res;
    }

    if (msg.type == "checklist") { // one list in a message: all of them would be too long for a line
        CockpitChecklist list;
        list.emergency = msg.emergency;
        list.title = std::move(msg.title);
        for (size_t i = 0; i + 1 < msg.lines.size(); i += 2) { // item, answer, item, answer ...
            list.items.push_back(std::move(msg.lines[i]));
            list.answers.push_back(std::move(msg.lines[i + 1]));
        }
        if (!list.items.empty()) state.checklists.push_back(std::move(list));
        res.checklistsChanged = true;
        return res;
    }

    if (msg.type == "missions") {
        state.missions = std::move(msg.items);
        state.selectedMissionId = std::move(msg.selectedId);
        return res;
    }

    if (msg.type == "aircraft_config") {
        AircraftConfig cfg;
        cfg.available = msg.available;
        cfg.missionId = std::move(msg.missionId);
        cfg.missionCode = std::move(msg.missionCode);
        cfg.aircraftLabel = std::move(msg.aircraft);
        cfg.departureIcao = std::move(msg.departureIcao);
        cfg.hasDeparturePos = msg.hasDeparturePos;
        cfg.departureLat = msg.departureLat;
        cfg.departureLon = msg.departureLon;
        cfg.departureParking = std::move(msg.departureParking);
        cfg.hasDepartureParkingPos = msg.hasDepartureParkingPos;
        cfg.departureParkingLat = msg.departureParkingLat;
        cfg.departureParkingLon = msg.departureParkingLon;
        cfg.departureParkingHdg = msg.departureParkingHdg;
        cfg.departureUtc = std::move(msg.departureUtc);
        cfg.departureEpochSec = parseIsoUtcEpoch(cfg.departureUtc);
        cfg.arrivalIcao = std::move(msg.arrivalIcao);
        cfg.alternateIcao = std::move(msg.alternateIcao);
        cfg.hasArrivalPos = msg.hasArrivalPos;
        cfg.arrivalLat = msg.arrivalLat;
        cfg.arrivalLon = msg.arrivalLon;
        cfg.arrivalParking = std::move(msg.arrivalParking);
        cfg.hasArrivalParkingPos = msg.hasArrivalParkingPos;
        cfg.arrivalParkingLat = msg.arrivalParkingLat;
        cfg.arrivalParkingLon = msg.arrivalParkingLon;
        cfg.arrivalParkingHdg = msg.arrivalParkingHdg;
        cfg.missionStarted = msg.missionStarted;
        cfg.missionCompleted = msg.missionCompleted;
        cfg.bowKg = msg.bowKg;
        cfg.payloadKg = msg.payloadKg;
        cfg.fuelKg = msg.fuelKg;
        cfg.fuelLbs = msg.fuelLbs;
        cfg.paxCount = msg.paxCount;
        cfg.baggageKg = msg.baggageKg;
        cfg.cargoKg = msg.cargoKg;
        cfg.plannedCruiseAltFt = msg.plannedCruiseAltFt;
        cfg.loadsInPounds = msg.loadsInPounds;
        cfg.weightsInKilograms = msg.weightsInKilograms;
        cfg.hasCg = msg.hasCg;
        cfg.cgArmIn = msg.cgArmIn;
        cfg.cgEnvelopePct = msg.cgEnvelopePct;
        cfg.cgShiftM = msg.cgShiftM;
        cfg.stationsKg = std::move(msg.stationsKg);
        if (cfg.missionStarted && !cfg.missionId.empty()) {
            state.startedMissionId = cfg.missionId;
        }
        if (cfg.missionCompleted && !cfg.missionId.empty()) {
            state.completedMissionId = cfg.missionId;
        }
        state.aircraftConfig = std::move(cfg);
        return res;
    }

    if (msg.type == "mission_completed") {
        const bool alreadyCompleted = !msg.id.empty() && state.completedMissionId == msg.id;
        res.missionCompletedReply = true;
        res.missionCompletedMessage = msg.message;
        res.openWindow = true;
        if (!alreadyCompleted) {
            res.chimeLevel = 1;
            res.speak = true;
            res.speakText = "Mission completed.";
        }
        if (!msg.id.empty()) {
            state.completedMissionId = msg.id;
            state.completedMessage = msg.message;
            if (state.aircraftConfig.missionId == msg.id) {
                state.aircraftConfig.missionCompleted = true;
            }
        }
        return res;
    }

    if (msg.type == "mission_started") {
        res.missionStartedReply = true;
        res.missionStartedOk = msg.ok;
        res.missionStartedMessage = msg.message;
        if (msg.ok && !msg.id.empty()) {
            state.startedMissionId = msg.id;
            state.startedMessage = msg.message;
            if (state.aircraftConfig.missionId == msg.id) {
                state.aircraftConfig.missionStarted = true;
            }
        }
        return res;
    }

    if (msg.type == "flight_plan") {
        res.flightPlanReply = true;
        res.flightPlanMissionId = msg.id;
        res.flightPlanName = msg.name;
        res.flightPlanMessage = msg.message;
        if (msg.ok) {
            for (const std::string& text : msg.lines) res.flightPlanText += text + "\n";
        }
        return res;
    }

    if (msg.type == "clear") {
        if (msg.id.empty()) return res;
        removeAlert(state, msg.id);
        return res;
    }

    if (msg.type == "alert") {
        if (msg.id.empty()) return res;
        if (msg.acknowledged) { // also sent for changes, and again after a reconnect: the crew has seen it
            removeAlert(state, msg.id);
            return res;
        }
        CockpitAlert alert;
        alert.id = msg.id;
        alert.revision = msg.revision;
        alert.level = msg.level.empty() ? "caution" : msg.level;
        alert.word = msg.word;
        alert.title = msg.title;
        alert.lines = msg.lines;
        alert.note = msg.note;
        alert.confidence = msg.confidence;
        alert.distanceNm = msg.distanceNm;
        alert.reachedUtc = msg.reachedUtc;
        alert.reachedEpochSec = parseIsoUtcEpoch(msg.reachedUtc);
        // The app's times can follow the simulator's clock. Kept here in the clock of nowEpochSec.
        if (const int64_t appNow = parseIsoUtcEpoch(msg.nowUtc); appNow > 0 && alert.reachedEpochSec > 0) {
            alert.reachedEpochSec += nowEpochSec - appNow;
        }
        alert.sound = msg.sound;
        alert.voiceAllowed = msg.voice;

        const bool isWarning = (alert.level == "warning");
        if (lowAgl && !isWarning && alert.sound) {
            alert.heldBelowAgl = true;
        }

        size_t idx = state.alerts.size();
        for (size_t k = 0; k < state.alerts.size(); ++k) {
            if (state.alerts[k].id == alert.id) {
                idx = k;
                break;
            }
        }
        if (idx < state.alerts.size()) {
            state.alerts[idx] = alert;
        } else {
            state.alerts.push_back(alert);
            idx = state.alerts.size() - 1;
        }

        if (!alert.heldBelowAgl) {
            state.currentIndex = idx;
            res.openWindow = true;
            res.newAlertArrived = true;
            if (alert.sound) {
                res.chimeLevel = isWarning ? 2 : 1;
                if (!lowAgl && alert.voiceAllowed) {
                    res.speak = true;
                    res.speakText = buildSpeakSentence(alert, nowEpochSec);
                }
            }
        }
        return res;
    }

    return res;
}

ApplyResult releaseHeldAlerts(PluginLinkState& state) {
    ApplyResult res;
    int maxChime = 0;
    size_t showIdx = state.alerts.size();
    for (size_t i = 0; i < state.alerts.size(); ++i) {
        if (!state.alerts[i].heldBelowAgl) continue;
        state.alerts[i].heldBelowAgl = false;
        showIdx = i;
        res.openWindow = true;
        res.newAlertArrived = true;
        const int lvl = (state.alerts[i].level == "warning") ? 2 : 1;
        if (lvl > maxChime) {
            maxChime = lvl;
            res.speak = true;
            res.speakText = buildSpeakSentence(state.alerts[i], static_cast<int64_t>(std::time(nullptr)));
        }
    }
    if (showIdx < state.alerts.size()) state.currentIndex = showIdx;
    res.chimeLevel = maxChime;
    return res;
}

std::vector<size_t> visibleAlerts(const PluginLinkState& state) {
    std::vector<size_t> out;
    for (size_t i = 0; i < state.alerts.size(); ++i) {
        if (!state.alerts[i].heldBelowAgl) out.push_back(i);
    }
    return out;
}

size_t currentAlert(const PluginLinkState& state) {
    const std::vector<size_t> visible = visibleAlerts(state);
    if (visible.empty()) return state.alerts.size();
    return std::find(visible.begin(), visible.end(), state.currentIndex) != visible.end() ? state.currentIndex : visible.front();
}

void stepAlert(PluginLinkState& state, int direction) {
    const std::vector<size_t> visible = visibleAlerts(state);
    if (visible.empty()) return;
    const auto n = static_cast<int>(visible.size());
    const auto pos = static_cast<int>(std::find(visible.begin(), visible.end(), currentAlert(state)) - visible.begin());
    state.currentIndex = visible[static_cast<size_t>(((pos + direction) % n + n) % n)];
}

std::string encodeHello(const std::string& pluginVersion, const std::string& xplaneVersion) {
    return "{\"type\":\"hello\",\"protocol\":" + std::to_string(kProtocolVersion) +
           ",\"version\":\"" + jsonEscape(pluginVersion) +
           "\",\"xplane\":\"" + jsonEscape(xplaneVersion) + "\"}\n";
}

std::string encodeAck(const std::string& id, int revision) {
    return "{\"type\":\"ack\",\"id\":\"" + jsonEscape(id) +
           "\",\"revision\":" + std::to_string(revision) + "}\n";
}

std::string encodeSelectMission(const std::string& missionId) {
    return "{\"type\":\"select_mission\",\"id\":\"" + jsonEscape(missionId) + "\"}\n";
}

std::string encodeStartMission(const std::string& missionId, bool aircraftConfigured,
                               const std::string& airportIcao, const std::string& simUtcIso) {
    return "{\"type\":\"start_mission\",\"id\":\"" + jsonEscape(missionId) +
           "\",\"aircraftConfigured\":" + std::string(aircraftConfigured ? "true" : "false") +
           ",\"airport\":\"" + jsonEscape(airportIcao) +
           "\",\"simUtc\":\"" + jsonEscape(simUtcIso) + "\"}\n";
}

std::string encodeEndMission(const std::string& missionId) {
    return "{\"type\":\"end_mission\",\"id\":\"" + jsonEscape(missionId) + "\"}\n";
}

std::string encodeAbortMission(const std::string& missionId) {
    return "{\"type\":\"abort_mission\",\"id\":\"" + jsonEscape(missionId) + "\"}\n";
}

std::string encodeCompleteMission(const std::string& missionId) {
    return "{\"type\":\"complete_mission\",\"id\":\"" + jsonEscape(missionId) + "\"}\n";
}

std::string flightPlanFormText(const AircraftConfig& cfg) {
    std::string out = "X-Plane's flight plan form: " + (cfg.alternateIcao.empty() ? "no alternate" : "alternate " + cfg.alternateIcao);
    if (cfg.plannedCruiseAltFt <= 0) return out;
    std::string feet = std::to_string(cfg.plannedCruiseAltFt);
    if (feet.size() > 3) feet.insert(feet.size() - 3, ",");
    return out + ", altitude " + feet + " ft";
}

std::string encodeRequestFlightPlan(const std::string& missionId) {
    return "{\"type\":\"request_flight_plan\",\"id\":\"" + jsonEscape(missionId) + "\"}\n";
}

std::string encodePing() {
    return "{\"type\":\"ping\"}\n";
}

std::string formatMissionTimer(double elapsedSec) {
    const int64_t total = std::max<int64_t>(0, static_cast<int64_t>(elapsedSec));
    const int64_t hh = total / 3600;
    const int64_t mm = (total % 3600) / 60;
    const int64_t ss = total % 60;
    char buf[32];
    std::snprintf(buf, sizeof(buf), "T+%02lld:%02lld:%02lld",
                  static_cast<long long>(hh),
                  static_cast<long long>(mm),
                  static_cast<long long>(ss));
    return buf;
}

std::string watchStatusMessage(const std::string& status) {
    if (status == "on") return "No significant change on the route.";
    if (status == "off_no_mission") return "Weather watch off: no active mission.";
    if (status == "off_not_real_weather") return "Weather watch off: X-Plane real weather is off.";
    if (status == "off_no_forecast") return "Weather watch off: no forecast files for this time.";
    if (status == "off_on_ground") return "Weather watch standby: on ground.";
    if (status == "off_off_route") return "Weather watch paused: more than 50 NM off route.";
    return "Weather watch paused.";
}

double greatCircleNm(double lat1Deg, double lon1Deg, double lat2Deg, double lon2Deg) {
    const double lat1 = lat1Deg * kPi / 180.0;
    const double lat2 = lat2Deg * kPi / 180.0;
    const double dLat = (lat2Deg - lat1Deg) * kPi / 180.0;
    const double dLon = (lon2Deg - lon1Deg) * kPi / 180.0;
    const double s1 = std::sin(dLat * 0.5);
    const double s2 = std::sin(dLon * 0.5);
    const double a = std::clamp(s1 * s1 + std::cos(lat1) * std::cos(lat2) * s2 * s2, 0.0, 1.0);
    return 2.0 * kEarthRadiusNm * std::asin(std::sqrt(a));
}

int64_t simUtcEpochFromDatarefs(int localDateDays, double zuluSec, double localSec,
                                double lonDeg, int64_t referenceEpochSec) {
    if (localDateDays < 0 || zuluSec < 0.0) return referenceEpochSec;
    int refYear = 2026;
    unsigned refM = 1, refD = 1;
    if (referenceEpochSec > 0) {
        civilFromDays(referenceEpochSec / 86400, refYear, refM, refD);
    }
    const int64_t dayShift = (localSec >= 0.0)
        ? static_cast<int64_t>(std::llround((localSec - zuluSec - lonDeg * 240.0) / 86400.0))
        : 0;
    const int64_t zSec = static_cast<int64_t>(std::llround(zuluSec));

    int64_t best = 0;
    int64_t bestDiff = INT64_MAX;
    for (int y = refYear - 1; y <= refYear + 1; ++y) {
        const int64_t jan1 = daysFromCivil(y, 1, 1);
        const int64_t cand = (jan1 + localDateDays + dayShift) * 86400LL + zSec;
        const int64_t diff = referenceEpochSec > 0 ? std::llabs(cand - referenceEpochSec) : 0;
        if (diff < bestDiff) {
            bestDiff = diff;
            best = cand;
        }
    }
    return best;
}

void computeSetTimeDatarefs(int64_t targetUtcEpochSec, double lonDeg,
                            int& outLocalDateDays, float& outZuluSec) {
    int64_t days = targetUtcEpochSec / 86400;
    int64_t rem = targetUtcEpochSec % 86400;
    if (rem < 0) {
        rem += 86400;
        --days;
    }
    int y = 2026;
    unsigned m = 1, d = 1;
    civilFromDays(days, y, m, d);
    const int64_t jan1 = daysFromCivil(y, 1, 1);
    const int64_t nextJan1 = daysFromCivil(y + 1, 1, 1);
    const int daysInYear = static_cast<int>(nextJan1 - jan1);
    int utcDay = static_cast<int>(days - jan1);

    const double estLocalSec = static_cast<double>(rem) + lonDeg * 240.0;
    int localDay = utcDay;
    if (estLocalSec >= 86400.0) localDay = (utcDay + 1) % daysInYear;
    else if (estLocalSec < 0.0) localDay = (utcDay - 1 + daysInYear) % daysInYear;

    outLocalDateDays = localDay;
    outZuluSec = static_cast<float>(rem);
}

PreflightReadiness evaluatePreflightReadiness(const AircraftConfig& cfg,
                                              bool onGround, double acLat, double acLon,
                                              int localDateDays, double zuluSec, double localSec,
                                              int64_t wallEpochSec,
                                              int weatherSource,
                                              bool loadOk) {
    PreflightReadiness r;
    r.onGround = onGround;

    if (cfg.hasDeparturePos) {
        r.airportKnown = true;
        r.distanceToDepNm = greatCircleNm(acLat, acLon, cfg.departureLat, cfg.departureLon);
        r.airportOk = onGround && (r.distanceToDepNm <= kDepartureMaxDistanceNm);
    } else {
        r.airportKnown = false;
        r.airportOk = false;
    }

    if (cfg.hasDepartureParkingPos && !cfg.departureParking.empty()) {
        r.parkingRequired = true;
        r.distanceToParkingM = greatCircleNm(acLat, acLon, cfg.departureParkingLat, cfg.departureParkingLon) * 1852.0;
        r.parkingOk = onGround && (r.distanceToParkingM <= kParkingMaxDistanceM);
    } else {
        r.parkingRequired = false;
        r.parkingOk = true;
    }

    const int64_t refEpoch = (cfg.departureEpochSec > 0) ? cfg.departureEpochSec : wallEpochSec;
    r.simUtcEpochSec = simUtcEpochFromDatarefs(localDateDays, zuluSec, localSec, acLon, refEpoch);
    r.depUtcEpochSec = cfg.departureEpochSec;

    if (cfg.departureEpochSec > 0) {
        r.timeKnown = true;
        const int64_t deltaSec = r.simUtcEpochSec - cfg.departureEpochSec;
        r.deltaMin = static_cast<int>(std::llround(static_cast<double>(deltaSec) / 60.0));
        // Valid window: at most 1 hour before briefing departure UTC (and up to 1 hour after).
        r.timeOk = (deltaSec >= -kMaxEarlyBeforeDepSec) && (deltaSec <= kMaxLateAfterDepSec);
    } else {
        r.timeKnown = false;
        r.timeOk = true; // mission has no departure time set
    }

    r.weatherSource = weatherSource;
    if (weatherSource >= 0) {
        r.weatherKnown = true;
        r.weatherOk = (weatherSource == 1); // X-Plane 12 Real Weather
    } else {
        r.weatherKnown = false;
        r.weatherOk = true; // dataref unavailable on older sim
    }

    r.loadRequired = (cfg.payloadKg > 1.0 || cfg.fuelKg > 1.0);
    r.loadOk = !r.loadRequired || loadOk;
    return r;
}

ArrivalReadiness evaluateArrivalReadiness(const AircraftConfig& cfg,
                                          bool onGround, double acLat, double acLon,
                                          double groundSpeedKts, bool anyEngineRunning,
                                          bool parkingBrakeSet) {
    ArrivalReadiness r;
    r.onGround = onGround;
    r.stopped = onGround && (groundSpeedKts < 1.5);
    r.enginesOff = !anyEngineRunning;
    r.parkingBrakeSet = parkingBrakeSet;

    if (cfg.hasArrivalPos) {
        r.airportKnown = true;
        r.distanceToArrNm = greatCircleNm(acLat, acLon, cfg.arrivalLat, cfg.arrivalLon);
        r.airportOk = onGround && (r.distanceToArrNm <= kDepartureMaxDistanceNm);
    } else {
        r.airportKnown = false;
        r.airportOk = false;
    }

    if (cfg.hasArrivalParkingPos && !cfg.arrivalParking.empty()) {
        r.parkingRequired = true;
        r.distanceToParkingM = greatCircleNm(acLat, acLon, cfg.arrivalParkingLat, cfg.arrivalParkingLon) * 1852.0;
        r.parkingOk = onGround && (r.distanceToParkingM <= kParkingMaxDistanceM);
    } else {
        r.parkingRequired = false;
        r.parkingOk = true;
    }
    return r;
}

void startMissionTimeline(MissionTimeline& tl, const AircraftConfig& cfg,
                          double simElapsedSec, int64_t simUtcSec) {
    tl = MissionTimeline{};
    tl.active = true;
    tl.missionId = cfg.missionId;
    tl.startElapsedSec = simElapsedSec;
    tl.plannedTakeoffUtcSec = cfg.departureEpochSec;
    tl.startedUtcSec = simUtcSec;
    tl.stage = TimelineStage::PreTakeoff;
    tl.progress01 = 0.0;
    if (cfg.hasDeparturePos && cfg.hasArrivalPos) {
        tl.totalRouteNm = greatCircleNm(cfg.departureLat, cfg.departureLon,
                                        cfg.arrivalLat, cfg.arrivalLon);
        tl.distToDestNm = tl.totalRouteNm;
    }
}

void markTimelineCompleted(MissionTimeline& tl, double simElapsedSec, int64_t simUtcSec,
                           const std::string& summary) {
    if (!tl.active) return;
    if (tl.parkingUtcSec == 0) tl.parkingUtcSec = simUtcSec;
    if (tl.completedUtcSec == 0) tl.completedUtcSec = simUtcSec;
    if (!tl.completed) tl.endElapsedSec = simElapsedSec;
    tl.awaitingAppCompletion = false;
    tl.completed = true;
    tl.stage = TimelineStage::Completed;
    tl.progress01 = 1.0;
    if (!summary.empty()) tl.completedSummary = summary;
}

void updateMissionTimeline(MissionTimeline& tl, const AircraftConfig& cfg,
                           int64_t simUtcSec,
                           bool onGround, double acLat, double acLon,
                           double altMslFt, double aglFt, double vsFpm,
                           double groundSpeedKts, bool anyEngineRunning,
                           bool parkingBrakeSet) {
    if (!tl.active || tl.completed) return;

    if (cfg.hasArrivalPos) {
        tl.distToDestNm = greatCircleNm(acLat, acLon, cfg.arrivalLat, cfg.arrivalLon);
    }

    // 1. Takeoff
    if (!onGround && tl.takeoffUtcSec == 0) {
        tl.takeoffUtcSec = simUtcSec;
        tl.stage = TimelineStage::Takeoff;
    }

    // Handle go-around / touch-and-go after touchdown
    if (!onGround && tl.landingUtcSec > 0 && aglFt > 100.0) {
        tl.landingUtcSec = 0;
        tl.parkingUtcSec = 0;
        tl.stage = (tl.descentUtcSec > 0) ? TimelineStage::Descent : TimelineStage::Takeoff;
    }

    if (!onGround) {
        if (altMslFt > tl.peakAltMslFt) tl.peakAltMslFt = altMslFt;

        // 2. Cruise
        if (tl.takeoffUtcSec > 0 && tl.cruiseUtcSec == 0) {
            const bool reachedPlanned = (cfg.plannedCruiseAltFt >= 4000) &&
                                        (altMslFt >= static_cast<double>(cfg.plannedCruiseAltFt) * 0.85) &&
                                        (std::abs(vsFpm) < 500.0);
            const bool leveledHigh = (cfg.plannedCruiseAltFt < 4000) &&
                                     (aglFt >= 3000.0) &&
                                     (std::abs(vsFpm) < 250.0);
            if (reachedPlanned || leveledHigh) {
                tl.cruiseUtcSec = simUtcSec;
                tl.stage = TimelineStage::Cruise;
            }
        }

        // 3. Descent
        if (tl.cruiseUtcSec > 0 && tl.descentUtcSec == 0) {
            const bool sustainedDescent = (vsFpm <= -400.0 && altMslFt <= tl.peakAltMslFt - 500.0);
            const bool belowCruiseBand = (tl.peakAltMslFt >= 4000.0 && altMslFt <= tl.peakAltMslFt * 0.82);
            if (sustainedDescent || belowCruiseBand) {
                tl.descentUtcSec = simUtcSec;
                tl.stage = TimelineStage::Descent;
            }
        }
    } else {
        // 4. Landing
        if (tl.takeoffUtcSec > 0 && tl.landingUtcSec == 0) {
            tl.landingUtcSec = simUtcSec;
            tl.stage = TimelineStage::Landing;
        }

        // 5. Parking & arrival criteria met: wait for Apron Dispatch to confirm mission_completed
        if (tl.landingUtcSec > 0) {
            const ArrivalReadiness arr = evaluateArrivalReadiness(
                cfg, onGround, acLat, acLon, groundSpeedKts, anyEngineRunning, parkingBrakeSet);
            if (arr.allMet()) {
                if (tl.parkingUtcSec == 0) tl.parkingUtcSec = simUtcSec;
                tl.awaitingAppCompletion = true;
                tl.stage = TimelineStage::Parking;
                tl.progress01 = 5.0 / 6.0;
                return;
            }
            tl.awaitingAppCompletion = false;
        }
    }

    // Compute smooth progress along the 7-node timeline (START=0, T/O=1/6, CRZ=2/6, DES=3/6, LDG=4/6, PARK=5/6, END=1)
    if (tl.takeoffUtcSec == 0) {
        tl.progress01 = (groundSpeedKts > 2.5) ? 0.08 : 0.0;
    } else if (tl.landingUtcSec == 0) {
        double gcFrac = 0.0;
        if (tl.totalRouteNm > 1.0) {
            gcFrac = std::clamp(1.0 - (tl.distToDestNm / tl.totalRouteNm), 0.0, 1.0);
        }
        double p = (1.0 / 6.0) + gcFrac * (3.0 / 6.0);
        if (tl.stage == TimelineStage::Cruise && p < (2.0 / 6.0)) p = 2.0 / 6.0;
        if (tl.stage == TimelineStage::Descent && p < (3.0 / 6.0)) p = 3.0 / 6.0;
        tl.progress01 = std::clamp(p, 1.0 / 6.0, 3.92 / 6.0);
    } else {
        // Landed, taxiing toward parking stand
        const ArrivalReadiness arr = evaluateArrivalReadiness(
            cfg, onGround, acLat, acLon, groundSpeedKts, anyEngineRunning, parkingBrakeSet);
        if (arr.parkingRequired && arr.parkingOk) {
            tl.progress01 = 5.0 / 6.0;
        } else if (arr.parkingRequired && arr.distanceToParkingM < 2000.0) {
            const double closeFrac = std::clamp(1.0 - (arr.distanceToParkingM / 2000.0), 0.0, 1.0);
            tl.progress01 = (4.0 / 6.0) + closeFrac * (1.0 / 6.0);
        } else if (arr.airportOk && groundSpeedKts < 1.5) {
            tl.progress01 = 5.0 / 6.0;
        } else {
            tl.progress01 = 4.25 / 6.0;
        }
    }
}

double crewWeightKg(double bowKg, double xpEmptyKg) {
    constexpr double kMaxCrewShare = 0.15; // of the BOW, with the catering and the crew's bags
    const double crew = bowKg - xpEmptyKg;
    return xpEmptyKg > 0.0 && crew > 0.0 && crew <= bowKg * kMaxCrewShare ? crew : 0.0;
}

std::vector<float> distributePayloadToStations(double totalPayloadKg,
                                               const std::vector<double>& briefingStationsKg,
                                               const std::vector<float>& xpStationMaxKg,
                                               const std::vector<float>& xpStationRefZ,
                                               double crewKg) {
    const size_t n = xpStationMaxKg.size();
    std::vector<float> out(n, 0.0f);
    if (n == 0 || (totalPayloadKg <= 0.0 && crewKg <= 0.0)) return out;

    std::vector<size_t> active;
    for (size_t i = 0; i < n; ++i) {
        if (xpStationMaxKg[i] > kMinStationKg) active.push_back(i);
    }
    if (active.empty()) return out;

    if (xpStationRefZ.size() == n) {
        std::stable_sort(active.begin(), active.end(), [&](size_t a, size_t b) {
            return xpStationRefZ[a] < xpStationRefZ[b];
        });
    }

    double crewLeft = std::max(0.0, crewKg);
    for (size_t idx : active) {
        const double put = std::min<double>(crewLeft, xpStationMaxKg[idx]);
        out[idx] = static_cast<float>(put);
        crewLeft -= put;
    }
    if (crewLeft > 0.01) out[active.front()] += static_cast<float>(crewLeft);
    if (totalPayloadKg <= 0.0) return out;

    if (!briefingStationsKg.empty()) {
        double sumBrief = 0.0;
        for (double w : briefingStationsKg) sumBrief += std::max(0.0, w);
        const double scale = (sumBrief > 0.01) ? (totalPayloadKg / sumBrief) : 1.0;

        double overflow = 0.0;
        for (size_t b = 0; b < briefingStationsKg.size(); ++b) {
            const double w = std::max(0.0, briefingStationsKg[b]) * scale;
            if (w <= 0.0) continue;
            const size_t slot = (briefingStationsKg.size() == active.size())
                ? b
                : (briefingStationsKg.size() == 1 ? 0
                   : static_cast<size_t>(std::lround(static_cast<double>(b) * (active.size() - 1) / (briefingStationsKg.size() - 1))));
            const size_t idx = active[std::min(slot, active.size() - 1)];
            const float cap = xpStationMaxKg[idx];
            const float room = std::max(0.0f, cap - out[idx]);
            const float put = static_cast<float>(std::min<double>(w, room));
            out[idx] += put;
            overflow += (w - put);
        }
        for (size_t idx : active) {
            if (overflow <= 0.01) break;
            const float room = std::max(0.0f, xpStationMaxKg[idx] - out[idx]);
            const float put = static_cast<float>(std::min<double>(overflow, room));
            out[idx] += put;
            overflow -= put;
        }
        if (overflow > 0.01) {
            double maxSum = 0.0;
            for (size_t idx : active) maxSum += xpStationMaxKg[idx];
            if (maxSum > 0.0) {
                for (size_t idx : active) {
                    out[idx] += static_cast<float>(overflow * (xpStationMaxKg[idx] / maxSum));
                }
            }
        }
        return out;
    }

    double roomSum = 0.0;
    for (size_t idx : active) roomSum += std::max(0.0f, xpStationMaxKg[idx] - out[idx]);
    if (roomSum <= 0.0) {
        out[active.back()] += static_cast<float>(totalPayloadKg);
        return out;
    }
    for (size_t idx : active) {
        out[idx] += static_cast<float>(totalPayloadKg * (std::max(0.0f, xpStationMaxKg[idx] - out[idx]) / roomSum));
    }
    return out;
}

std::vector<float> distributeFuelToTanks(double totalFuelKg, const std::vector<float>& tankRatios) {
    const size_t n = tankRatios.size();
    std::vector<float> out(n, 0.0f);
    if (n == 0 || totalFuelKg <= 0.0) return out;

    double ratioSum = 0.0;
    for (float r : tankRatios) {
        if (r > 0.0f && std::isfinite(r)) ratioSum += r;
    }
    if (ratioSum > 1e-4) {
        for (size_t i = 0; i < n; ++i) {
            if (tankRatios[i] > 0.0f && std::isfinite(tankRatios[i])) {
                out[i] = static_cast<float>(totalFuelKg * (tankRatios[i] / ratioSum));
            }
        }
    } else {
        out[0] = static_cast<float>(totalFuelKg);
    }
    return out;
}

float computeTargetCgOffsetZ(const AircraftConfig& cfg, float acfCgZFwd, float acfCgZAft) {
    const bool validLimits = std::isfinite(acfCgZFwd) && std::isfinite(acfCgZAft) && (acfCgZAft > acfCgZFwd + 0.005f);
    if (cfg.cgEnvelopePct >= 0.0 && validLimits) {
        const float frac = static_cast<float>(std::clamp(cfg.cgEnvelopePct / 100.0, 0.0, 1.0));
        return acfCgZFwd + frac * (acfCgZAft - acfCgZFwd);
    }
    float z = static_cast<float>(cfg.cgShiftM);
    if (validLimits) z = std::clamp(z, acfCgZFwd, acfCgZAft);
    return z;
}

} // namespace apron_plugin
