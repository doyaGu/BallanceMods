#include "TASRecord.h"

#include <cstdio>
#include <cstring>
#include <fstream>
#include <iostream>
#include <iterator>
#include <sstream>
#include <stdexcept>
#include <string>

namespace {
constexpr uint8_t InputState::*keys[] = {
    &InputState::keyUp, &InputState::keyDown, &InputState::keyLeft, &InputState::keyRight,
    &InputState::keyShift, &InputState::keySpace, &InputState::keyQ, &InputState::keyEsc,
    &InputState::keyEnter
};

void Check(bool result, const char *message) {
    if (!result)
        throw std::runtime_error(message);
}

void TestLegacyBits() {
    for (uint32_t mask = 0; mask < 512; ++mask) {
        GameFrame frame(1000.0f / 264);
        for (size_t i = 0; i < 9; ++i)
            frame.inputState.*keys[i] = static_cast<uint8_t>(2 | ((mask >> i) & 1));

        std::ostringstream out(std::ios::binary);
        Check(frame.SerializeLegacy(out), "legacy write");
        const auto data = out.str();
        Check(data.size() == 8, "legacy frame size");
        Check(std::memcmp(data.data(), &frame.deltaTime, 4) == 0, "legacy float");
        Check(std::memcmp(data.data() + 4, &mask, 4) == 0, "legacy bit positions");
        std::istringstream in(data, std::ios::binary);
        GameFrame decoded;
        Check(decoded.DeserializeLegacy(in), "legacy read");
        Check(decoded.deltaTime == frame.deltaTime, "delta round trip");
        for (size_t i = 0; i < 9; ++i)
            Check(decoded.inputState.*keys[i] == ((mask >> i) & 1), "legacy key decode");
        std::istringstream shortFrame(data.substr(0, 7), std::ios::binary);
        Check(!decoded.DeserializeLegacy(shortFrame), "truncated legacy frame");
    }
}

void MakeRecord(const char *path, bool legacy) {
    TASRecord record("example", path, legacy);
    record.SetFlags(0x12345678);
    record.SetMapName("Level_01");
    auto &sector = record.NewSector();
    sector.id = 7;
    sector.startPosition = VxVector(1, 2, 3);
    sector.endPosition = VxVector(4, 5, 6);
    sector.objects = {1, 2, 3};
    GameFrame frame(1000.0f / 264);
    frame.inputState.keyUp = 1;
    frame.inputState.keyEsc = 2;
    frame.inputState.keyEnter = 3;
    record.NewFrame(frame);
    record.NewFrame(GameFrame(5.0f));
    record.Save();
}

void Reject(TASRecord &record, const std::string &data) {
    std::ofstream file(record.GetPath(), std::ios::binary);
    file.write(data.data(), static_cast<std::streamsize>(data.size()));
    file.close();
    Check(file.good(), "invalid fixture write");
    try {
        record.Load();
    } catch (const std::runtime_error &) {
        Check(!record.IsLoaded(), "failed record remained loaded");
        return;
    }
    throw std::runtime_error("corrupt record accepted");
}

void TestFiles(const char *path) {
    TASRecord record("test", path, true);
    for (bool legacy : {false, true}) {
        MakeRecord(path, legacy);
        record.Load();
        Check(record.IsLoaded() && record.IsLegacy() == legacy, "auto-detect file format");
        Check(record.GetFrameCount() == 2 && record.GetFrameIndex() == 0, "frame count/index");
        const auto &first = record.GetFrame(0);
        Check(first.deltaTime == 1000.0f / 264 && record.GetFrame(1).deltaTime == 5.0f, "delta values");
        Check(first.inputState.keyUp == 1 && first.inputState.keyEnter == (legacy ? 1 : 3) &&
              first.inputState.keyEsc == (legacy ? 0 : 2), "key states");
        Check(record.GetFlags() == (legacy ? 0 : 0x12345678), "file flags");
        Check(record.GetMapName() == (legacy ? "" : "Level_01"), "map name");
        Check(record.GetSectorCount() == (legacy ? 0 : 1), "sectors");
        if (!legacy)
            Check(record.GetCurrentSector().id == 7 && record.GetCurrentSector().objects.size() == 3, "sector data");
        record.NextFrame();
        std::ifstream file(path, std::ios::binary);
        std::string data{std::istreambuf_iterator<char>(file), std::istreambuf_iterator<char>()};
        file.close();
        Check(data.size() > 12, "saved data length");
        Reject(record, data.substr(0, 3));
        Reject(record, data.substr(0, data.size() - 1));
        data[legacy ? 0 : 12] ^= 1;
        Reject(record, data);
    }
}
} // namespace

int main() {
    const auto *path = "TASRecordTests.tmp";
    try {
        TestLegacyBits();
        TestFiles(path);
    } catch (const std::exception &ex) {
        std::remove(path);
        std::cerr << ex.what() << '\n';
        return 1;
    }
    std::remove(path);
    return 0;
}
