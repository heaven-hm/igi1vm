#include <cstdio>
#include <cstdlib>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <sstream>
#include <string>

#include "model.h"

#define CHECK(condition)                                                       \
    do {                                                                       \
        if (!(condition)) {                                                    \
            std::fprintf(stderr, "CHECK failed at %s:%d: %s\n", __FILE__,      \
                         __LINE__, #condition);                                \
            std::exit(1);                                                      \
        }                                                                      \
    } while (0)

namespace {

void write_text(const std::filesystem::path &path, const std::string &text)
{
    std::ofstream stream(path, std::ios::binary);
    CHECK(static_cast<bool>(stream) && "could not write fixture");
    stream << text;
}

std::string read_text(const std::filesystem::path &path)
{
    std::ifstream stream(path, std::ios::binary);
    std::ostringstream buffer;
    buffer << stream.rdbuf();
    return buffer.str();
}

} // namespace

int main(int argc, char **argv)
{
    std::filesystem::path temporary =
        std::filesystem::temp_directory_path() / "igi1vm-gui-e2e";
    std::filesystem::create_directories(temporary);
    std::filesystem::path qas = temporary / "stack-sum.qas";
    std::filesystem::path qvm = temporary / "stack-sum.qvm";
    write_text(qas, "PUSH 1234\nPUSH1\nADD\nBRK\n");

    GuiModel model;
    model.qas_path = qas.string();
    model.qvm_path = qvm.string();
    CHECK(model.assemble());
    CHECK(model.has_image);
    CHECK(model.image_info.instruction_count == 4);

    CHECK(model.open_qvm(qvm.string()));
    CHECK(model.verify_roundtrip());
    CHECK(model.roundtrip_ok);

    CHECK(model.run());
    CHECK(model.has_snapshot);
    CHECK(model.snapshot.error == 0);
    CHECK(model.snapshot.stop != 0);
    CHECK(model.snapshot.stack_depth == 1);
    CHECK(model.snapshot.stack_values[0] == 1235);
    CHECK(model.snapshot.stack_types[0] == 1);
    std::cout << "GUI e2e: assemble, disassemble, byte-identical round-trip, run, "
                 "inspector state pc="
              << model.snapshot.pc << " sp=" << model.snapshot.sp
              << " stack[0]=" << model.snapshot.stack_values[0] << "\n";

    const char *game_data = std::getenv("IGI1VM_GAME_DATA");
    std::string game_qvm;
    if (game_data != nullptr && *game_data != '\0')
        game_qvm = std::string(game_data) + "/config.qvm";
    else if (argc > 1)
        game_qvm = argv[1];
    if (!game_qvm.empty() && std::filesystem::exists(game_qvm)) {
        GuiModel game;
        CHECK(game.open_qvm(game_qvm));
        CHECK(game.has_image);
        CHECK(game.image_info.instruction_count > 0);
        CHECK(game.verify_roundtrip());
        CHECK(game.roundtrip_ok);
        std::cout << "GUI e2e: real game image " << game_qvm
                  << " disassembled and reassembled byte-identically ("
                  << game.image_info.instruction_count << " instructions)\n";
    } else {
        std::cout << "GUI e2e: real game image check skipped (set IGI1VM_GAME_DATA)\n";
    }

    std::filesystem::remove_all(temporary);
    std::cout << "igi1vm GUI end-to-end tests passed\n";
    return 0;
}
