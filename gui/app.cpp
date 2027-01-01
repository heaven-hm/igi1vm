#include <GLFW/glfw3.h>

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <string>
#include <vector>

#include "imgui.h"
#include "imgui_impl_glfw.h"
#include "imgui_impl_opengl3.h"
#include "model.h"

namespace {

struct AppState {
    GuiModel model;
    char qvm_buffer[1024] = {0};
    char qas_buffer[1024] = {0};
    char opcode_filter[64] = {0};
    int active_tab = 0;
    bool force_tab = true;
};

ImVec4 color_hex(unsigned int hex, float alpha = 1.0f)
{
    return ImVec4(((hex >> 16) & 0xFF) / 255.0f, ((hex >> 8) & 0xFF) / 255.0f,
                  (hex & 0xFF) / 255.0f, alpha);
}

void apply_theme()
{
    ImGuiStyle &style = ImGui::GetStyle();
    style.WindowRounding = 0.0f;
    style.ChildRounding = 10.0f;
    style.FrameRounding = 7.0f;
    style.GrabRounding = 6.0f;
    style.TabRounding = 8.0f;
    style.ScrollbarRounding = 8.0f;
    style.WindowPadding = ImVec2(18, 16);
    style.FramePadding = ImVec2(12, 8);
    style.ItemSpacing = ImVec2(10, 9);
    style.ItemInnerSpacing = ImVec2(8, 6);

    ImVec4 *colors = style.Colors;
    colors[ImGuiCol_Text] = color_hex(0xE2E8F0);
    colors[ImGuiCol_TextDisabled] = color_hex(0x64748B);
    colors[ImGuiCol_WindowBg] = color_hex(0x080F1C);
    colors[ImGuiCol_ChildBg] = color_hex(0x0D182C);
    colors[ImGuiCol_PopupBg] = color_hex(0x0D182C);
    colors[ImGuiCol_Border] = color_hex(0x1E3A5F);
    colors[ImGuiCol_FrameBg] = color_hex(0x111C33);
    colors[ImGuiCol_FrameBgHovered] = color_hex(0x16274A);
    colors[ImGuiCol_FrameBgActive] = color_hex(0x1A3159);
    colors[ImGuiCol_TitleBg] = color_hex(0x0B1220);
    colors[ImGuiCol_TitleBgActive] = color_hex(0x0B1220);
    colors[ImGuiCol_Button] = color_hex(0x1D4ED8);
    colors[ImGuiCol_ButtonHovered] = color_hex(0x2563EB);
    colors[ImGuiCol_ButtonActive] = color_hex(0x1E40AF);
    colors[ImGuiCol_Header] = color_hex(0x0F223D);
    colors[ImGuiCol_HeaderHovered] = color_hex(0x16345A);
    colors[ImGuiCol_HeaderActive] = color_hex(0x1B4070);
    colors[ImGuiCol_Tab] = color_hex(0x0D182C);
    colors[ImGuiCol_TabHovered] = color_hex(0x1D4ED8);
    colors[ImGuiCol_TabSelected] = color_hex(0x1D4ED8);
    colors[ImGuiCol_Separator] = color_hex(0x1E3A5F);
    colors[ImGuiCol_ScrollbarBg] = color_hex(0x0A1220);
    colors[ImGuiCol_ScrollbarGrab] = color_hex(0x1E3A5F);
    colors[ImGuiCol_CheckMark] = color_hex(0x38BDF8);
    colors[ImGuiCol_TableHeaderBg] = color_hex(0x0F223D);
    colors[ImGuiCol_TableBorderStrong] = color_hex(0x1E3A5F);
    colors[ImGuiCol_TableBorderLight] = color_hex(0x152C4A);
    colors[ImGuiCol_TableRowBg] = color_hex(0x0B1220, 0.55f);
    colors[ImGuiCol_TableRowBgAlt] = color_hex(0x0D182C, 0.55f);
}

void sync_paths_from_model(AppState &state)
{
    std::snprintf(state.qvm_buffer, sizeof state.qvm_buffer, "%s",
                  state.model.qvm_path.c_str());
    std::snprintf(state.qas_buffer, sizeof state.qas_buffer, "%s",
                  state.model.qas_path.c_str());
}

void text_colored(const char *text, unsigned int color)
{
    ImGui::PushStyleColor(ImGuiCol_Text, color_hex(color));
    ImGui::TextUnformatted(text);
    ImGui::PopStyleColor();
}

void key_value(const char *label, const std::string &value)
{
    ImGui::TextDisabled("%s", label);
    ImGui::SameLine(140.0f);
    ImGui::TextUnformatted(value.c_str());
}

const char *type_name(int32_t tag)
{
    switch (tag) {
    case 1: return "INT";
    case 2: return "REAL";
    case 3: return "STRING";
    case 4: return "NAME";
    case 5: return "ADDRESS";
    case 6: return "SYMBOL";
    case 7: return "DATA";
    default: return "UNKNOWN";
    }
}

void draw_header(AppState &state)
{
    ImGui::PushStyleColor(ImGuiCol_ChildBg, color_hex(0x0B1220));
    ImGui::BeginChild("header", ImVec2(0, 82), ImGuiChildFlags_Borders);
    ImGui::SetCursorPos(ImVec2(20, 18));
    ImGui::PushStyleColor(ImGuiCol_Button, color_hex(0x2563EB));
    ImGui::Button("VM", ImVec2(46, 46));
    ImGui::PopStyleColor();
    ImGui::SameLine();
    ImGui::BeginGroup();
    ImGui::SetCursorPosY(ImGui::GetCursorPosY() - 2);
    ImGui::TextColored(color_hex(0xF8FAFC), "igi1vm");
    ImGui::SameLine();
    ImGui::TextColored(color_hex(0x38BDF8), "GUI");
    ImGui::TextDisabled("Project I.G.I. (2000) QVM assembler, disassembler and VM");
    ImGui::EndGroup();
    ImGui::SameLine(ImGui::GetWindowWidth() - 250);
    ImGui::TextDisabled("v%s  ·  GPL-2.0", igi1vm_version());
    ImGui::EndChild();
    ImGui::PopStyleColor();
}

void draw_action_button(const char *label, bool primary = false)
{
    if (primary)
        ImGui::PushStyleColor(ImGuiCol_Button, color_hex(0x2563EB));
    ImGui::Button(label, ImVec2(-1, 0));
    if (primary)
        ImGui::PopStyleColor();
}

void draw_sidebar(AppState &state)
{
    GuiModel &model = state.model;
    ImGui::PushStyleColor(ImGuiCol_ChildBg, color_hex(0x0D182C));
    ImGui::BeginChild("sidebar", ImVec2(360, 0), ImGuiChildFlags_Borders);
    ImGui::PopStyleColor();

    text_colored("FILES", 0x7DD3FC);
    ImGui::Spacing();
    ImGui::TextDisabled("QVM image");
    ImGui::SetNextItemWidth(-1);
    ImGui::InputText("##qvm", state.qvm_buffer, sizeof state.qvm_buffer);
    ImGui::TextDisabled("QAS text");
    ImGui::SetNextItemWidth(-1);
    ImGui::InputText("##qas", state.qas_buffer, sizeof state.qas_buffer);
    model.qvm_path = state.qvm_buffer;
    model.qas_path = state.qas_buffer;

    ImGui::Spacing();
    if (ImGui::Button("Open QVM", ImVec2(-1, 0))) {
        state.active_tab = 0;
        model.open_qvm(model.qvm_path);
        if (!model.qas_path.empty())
            std::snprintf(state.qas_buffer, sizeof state.qas_buffer, "%s",
                          model.qas_path.c_str());
    }
    ImGui::Spacing();
    text_colored("ACTIONS", 0x7DD3FC);
    if (ImGui::Button("Disassemble -> QAS", ImVec2(-1, 0))) {
        state.active_tab = 0;
        model.disassemble();
    }
    if (ImGui::Button("Assemble QAS -> QVM", ImVec2(-1, 0)))
        model.assemble();
    if (ImGui::Button("Run VM", ImVec2(-1, 0))) {
        state.active_tab = 1;
        model.run();
    }
    if (ImGui::Button("Verify round-trip", ImVec2(-1, 0)))
        model.verify_roundtrip();

    ImGui::Spacing();
    ImGui::Separator();
    ImGui::Spacing();
    text_colored("STATUS", 0x7DD3FC);
    ImGui::PushTextWrapPos(ImGui::GetCursorPosX() + ImGui::GetContentRegionAvail().x);
    if (!model.error.empty()) {
        ImGui::TextColored(color_hex(0xF87171), "%s", model.error.c_str());
    } else {
        ImGui::TextWrapped("%s", model.status.c_str());
    }
    ImGui::PopTextWrapPos();

    if (model.has_image) {
        ImGui::Spacing();
        ImGui::Separator();
        ImGui::Spacing();
        text_colored("IMAGE", 0x7DD3FC);
        key_value("Version", std::to_string(model.image_info.version_major) + "." +
                                std::to_string(model.image_info.version_minor));
        key_value("File size", std::to_string(model.image_info.file_size) + " bytes");
        key_value("Code", std::to_string(model.image_info.code_offset) + " / " +
                              std::to_string(model.image_info.code_size) + " bytes");
        key_value("Instructions", std::to_string(model.image_info.instruction_count));
        key_value("Identifiers", std::to_string(model.image_info.identifier_count));
        key_value("Strings", std::to_string(model.image_info.string_count));
    }

    if (model.has_snapshot) {
        ImGui::Spacing();
        ImGui::Separator();
        ImGui::Spacing();
        text_colored("VM SUMMARY", 0x7DD3FC);
        key_value("PC", std::to_string(model.snapshot.pc));
        key_value("SP", std::to_string(model.snapshot.sp));
        key_value("Error", std::to_string(model.snapshot.error));
        key_value("Stop", model.snapshot.stop ? "true" : "false");
    }
    ImGui::EndChild();
}

void draw_disassembly(const GuiModel &model)
{
    ImGui::TextColored(color_hex(0x7DD3FC), "DISASSEMBLY");
    ImGui::SameLine();
    ImGui::TextDisabled("opcode / mnemonic view");
    ImGui::Spacing();
    if (model.disassembly_rows.empty()) {
        ImGui::TextDisabled("No disassembly loaded. Open a .qvm image or press Disassemble.");
        return;
    }
    ImGui::PushStyleColor(ImGuiCol_ChildBg, color_hex(0x080F1C));
    ImGui::BeginChild("disasm_scroll", ImVec2(0, 0), ImGuiChildFlags_Borders);
    ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(6, 3));
    for (const DisassemblyRow &row : model.disassembly_rows) {
        ImGui::TextDisabled("%s", row.offset.c_str());
        ImGui::SameLine(64);
        const char *space = std::strchr(row.text.c_str(), ' ');
        if (space != nullptr) {
            std::string mnemonic(row.text.c_str(), space);
            ImGui::TextColored(color_hex(0x38BDF8), "%s", mnemonic.c_str());
            ImGui::SameLine(64 + 120);
            ImGui::TextUnformatted(space + 1);
        } else {
            ImGui::TextColored(color_hex(0x38BDF8), "%s", row.text.c_str());
        }
    }
    ImGui::PopStyleVar();
    ImGui::EndChild();
    ImGui::PopStyleColor();
}

void draw_inspector(const GuiModel &model)
{
    ImGui::TextColored(color_hex(0x7DD3FC), "VM INSPECTOR");
    ImGui::SameLine();
    ImGui::TextDisabled("final state and operand stack");
    ImGui::Spacing();
    if (!model.has_snapshot) {
        ImGui::TextDisabled("Run a .qvm to inspect pc, sp, stack cells and error state.");
        return;
    }
    const igi1vm_vm_snapshot &s = model.snapshot;
    auto stat_card = [](const char *label, const std::string &value, unsigned int color) {
        ImGui::BeginChild(label, ImVec2(150, 74), ImGuiChildFlags_Borders);
        ImGui::TextDisabled("%s", label);
        ImGui::TextColored(color_hex(color), "%s", value.c_str());
        ImGui::EndChild();
    };
    stat_card("PC", std::to_string(s.pc), 0xF8FAFC);
    ImGui::SameLine();
    stat_card("SP", std::to_string(s.sp), 0xF8FAFC);
    ImGui::SameLine();
    stat_card("TSP", std::to_string(s.tsp), 0xF8FAFC);
    ImGui::SameLine();
    stat_card("ERROR", std::to_string(s.error), s.error == 0 ? 0x4ADE80 : 0xF87171);
    ImGui::SameLine();
    stat_card("STOP", s.stop ? "true" : "false", s.stop ? 0x4ADE80 : 0xF8FAFC);

    ImGui::Spacing();
    ImGui::TextDisabled("code size: %d   stack size: %d   depth: %d   error pc: %d",
                        s.code_size, s.stack_size, s.stack_depth, s.error_pc);
    if (s.message[0] != '\0')
        ImGui::TextColored(color_hex(0xFBBF24), "message: %s", s.message);

    ImGui::Spacing();
    ImGui::TextColored(color_hex(0x7DD3FC), "STACK CELLS");
    ImGui::Spacing();
    if (ImGui::BeginTable("stack_cells", 4,
                          ImGuiTableFlags_Borders | ImGuiTableFlags_RowBg |
                              ImGuiTableFlags_ScrollY,
                          ImVec2(0, 240))) {
        ImGui::TableSetupColumn("#", ImGuiTableColumnFlags_WidthFixed, 46);
        ImGui::TableSetupColumn("type", ImGuiTableColumnFlags_WidthFixed, 120);
        ImGui::TableSetupColumn("value", ImGuiTableColumnFlags_WidthStretch);
        ImGui::TableSetupColumn("hex / float", ImGuiTableColumnFlags_WidthStretch);
        ImGui::TableHeadersRow();
        if (s.stack_depth == 0) {
            ImGui::TableNextRow();
            ImGui::TableSetColumnIndex(0);
            ImGui::TextDisabled("(empty)");
        }
        int copy = std::min(s.stack_depth, IGI1VM_SNAPSHOT_STACK_CELLS);
        for (int i = 0; i < copy; i++) {
            ImGui::TableNextRow();
            ImGui::TableSetColumnIndex(0);
            ImGui::Text("%d", i);
            ImGui::TableSetColumnIndex(1);
            ImGui::TextColored(color_hex(0x7DD3FC), "%s", type_name(s.stack_types[i]));
            ImGui::TableSetColumnIndex(2);
            ImGui::Text("%d", s.stack_values[i]);
            ImGui::TableSetColumnIndex(3);
            float real = 0.0f;
            std::memcpy(&real, &s.stack_values[i], sizeof real);
            ImGui::TextDisabled("0x%08X   %.4f", static_cast<unsigned>(s.stack_values[i]),
                                real);
        }
        ImGui::EndTable();
    }
    ImGui::Spacing();
    if (model.roundtrip_ok)
        ImGui::TextColored(color_hex(0x4ADE80), "✓ round-trip byte-identical");
    else
        ImGui::TextDisabled("round-trip not checked yet");
}

void draw_opcodes(AppState &state)
{
    ImGui::TextColored(color_hex(0x7DD3FC), "OPCODE REFERENCE");
    ImGui::SameLine();
    ImGui::TextDisabled("Project I.G.I. QVM ISA");
    ImGui::SetNextItemWidth(280);
    ImGui::InputTextWithHint("##filter", "Filter mnemonic or handler...",
                             state.opcode_filter, sizeof state.opcode_filter);
    ImGui::Spacing();
    std::string filter = state.opcode_filter;
    std::transform(filter.begin(), filter.end(), filter.begin(),
                   [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    if (ImGui::BeginTable("opcodes", 7,
                          ImGuiTableFlags_Borders | ImGuiTableFlags_RowBg |
                              ImGuiTableFlags_ScrollY,
                          ImVec2(0, 0))) {
        ImGui::TableSetupColumn("OP", ImGuiTableColumnFlags_WidthFixed, 44);
        ImGui::TableSetupColumn("MNEMONIC", ImGuiTableColumnFlags_WidthFixed, 84);
        ImGui::TableSetupColumn("ENCODING", ImGuiTableColumnFlags_WidthFixed, 78);
        ImGui::TableSetupColumn("OPERAND", ImGuiTableColumnFlags_WidthFixed, 120);
        ImGui::TableSetupColumn("STACK", ImGuiTableColumnFlags_WidthFixed, 130);
        ImGui::TableSetupColumn("HANDLER", ImGuiTableColumnFlags_WidthFixed, 205);
        ImGui::TableSetupColumn("QUAKE III", ImGuiTableColumnFlags_WidthFixed, 120);
        ImGui::TableHeadersRow();
        for (const OpcodeRow &row : state.model.opcodes()) {
            if (!filter.empty()) {
                std::string haystack = std::string(row.mnemonic) + " " + row.handler + " " +
                                       row.quake;
                std::transform(haystack.begin(), haystack.end(), haystack.begin(),
                               [](unsigned char c) {
                                   return static_cast<char>(std::tolower(c));
                               });
                if (haystack.find(filter) == std::string::npos)
                    continue;
            }
            ImGui::TableNextRow();
            ImGui::TableSetColumnIndex(0);
            ImGui::TextDisabled("0x%02X", row.code);
            ImGui::TableSetColumnIndex(1);
            ImGui::TextColored(color_hex(0x38BDF8), "%s", row.mnemonic);
            ImGui::TableSetColumnIndex(2);
            ImGui::TextUnformatted(row.encoding);
            ImGui::TableSetColumnIndex(3);
            ImGui::TextUnformatted(row.operand);
            ImGui::TableSetColumnIndex(4);
            ImGui::TextUnformatted(row.stack);
            ImGui::TableSetColumnIndex(5);
            ImGui::TextUnformatted(row.handler);
            ImGui::TableSetColumnIndex(6);
            ImGui::TextDisabled("%s", row.quake);
        }
        ImGui::EndTable();
    }
}

void draw_main(AppState &state)
{
    ImGui::PushStyleColor(ImGuiCol_ChildBg, color_hex(0x0D182C));
    ImGui::BeginChild("main", ImVec2(0, 0), ImGuiChildFlags_Borders);
    ImGui::PopStyleColor();
    if (ImGui::BeginTabBar("tabs", ImGuiTabBarFlags_None)) {
        ImGuiTabItemFlags disasm_flags =
            (state.force_tab && state.active_tab == 0) ? ImGuiTabItemFlags_SetSelected : 0;
        if (ImGui::BeginTabItem("Disassembly", nullptr, disasm_flags)) {
            draw_disassembly(state.model);
            ImGui::EndTabItem();
        }
        ImGuiTabItemFlags inspector_flags =
            (state.force_tab && state.active_tab == 1) ? ImGuiTabItemFlags_SetSelected : 0;
        if (ImGui::BeginTabItem("Inspector", nullptr, inspector_flags)) {
            draw_inspector(state.model);
            ImGui::EndTabItem();
        }
        ImGuiTabItemFlags opcode_flags =
            (state.force_tab && state.active_tab == 2) ? ImGuiTabItemFlags_SetSelected : 0;
        if (ImGui::BeginTabItem("Opcode Reference", nullptr, opcode_flags)) {
            draw_opcodes(state);
            ImGui::EndTabItem();
        }
        ImGui::EndTabBar();
    }
    state.force_tab = false;
    ImGui::EndChild();
}

void draw_frame(AppState &state, float width, float height)
{
    ImGui::SetNextWindowPos(ImVec2(0, 0));
    ImGui::SetNextWindowSize(ImVec2(width, height));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(12, 12));
    ImGui::Begin("root", nullptr,
                 ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove |
                     ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoSavedSettings |
                     ImGuiWindowFlags_NoBringToFrontOnFocus);
    ImGui::PopStyleVar();
    draw_header(state);
    ImGui::Spacing();
    draw_sidebar(state);
    ImGui::SameLine();
    draw_main(state);
    ImGui::End();
}

bool write_ppm(const char *path, int width, int height)
{
    std::vector<unsigned char> pixels(static_cast<size_t>(width) * height * 3);
    glPixelStorei(GL_PACK_ALIGNMENT, 1);
    glReadPixels(0, 0, width, height, GL_RGB, GL_UNSIGNED_BYTE, pixels.data());
    FILE *stream = std::fopen(path, "wb");
    if (stream == nullptr)
        return false;
    std::fprintf(stream, "P6\n%d %d\n255\n", width, height);
    for (int y = height - 1; y >= 0; y--)
        std::fwrite(pixels.data() + static_cast<size_t>(y) * width * 3, 1,
                    static_cast<size_t>(width) * 3, stream);
    std::fclose(stream);
    return true;
}

struct Options {
    std::string qvm_path;
    std::string qas_path;
    std::string screenshot_path;
    std::string tab = "disasm";
    int width = 1440;
    int height = 900;
    bool hidden = false;
    bool run = false;
    bool roundtrip = false;
};

Options parse_options(int argc, char **argv)
{
    Options options;
    for (int i = 1; i < argc; i++) {
        std::string argument = argv[i];
        if (argument == "--qvm" && i + 1 < argc)
            options.qvm_path = argv[++i];
        else if (argument == "--qas" && i + 1 < argc)
            options.qas_path = argv[++i];
        else if (argument == "--screenshot" && i + 1 < argc)
            options.screenshot_path = argv[++i];
        else if (argument == "--tab" && i + 1 < argc)
            options.tab = argv[++i];
        else if (argument == "--width" && i + 1 < argc)
            options.width = std::atoi(argv[++i]);
        else if (argument == "--height" && i + 1 < argc)
            options.height = std::atoi(argv[++i]);
        else if (argument == "--hidden")
            options.hidden = true;
        else if (argument == "--run")
            options.run = true;
        else if (argument == "--roundtrip")
            options.roundtrip = true;
    }
    return options;
}

} // namespace

int main(int argc, char **argv)
{
    Options options = parse_options(argc, argv);
    if (!glfwInit()) {
        std::fprintf(stderr, "igi1vm-gui: failed to initialise GLFW\n");
        return 1;
    }
    glfwWindowHint(GLFW_CONTEXT_VERSION_MAJOR, 3);
    glfwWindowHint(GLFW_CONTEXT_VERSION_MINOR, 2);
    glfwWindowHint(GLFW_OPENGL_PROFILE, GLFW_OPENGL_CORE_PROFILE);
    glfwWindowHint(GLFW_OPENGL_FORWARD_COMPAT, GLFW_TRUE);
    glfwWindowHint(GLFW_VISIBLE, options.hidden ? GLFW_FALSE : GLFW_TRUE);
    GLFWwindow *window = glfwCreateWindow(options.width, options.height, "igi1vm GUI",
                                          nullptr, nullptr);
    if (window == nullptr) {
        std::fprintf(stderr, "igi1vm-gui: failed to create window\n");
        glfwTerminate();
        return 1;
    }
    glfwMakeContextCurrent(window);
    glfwSwapInterval(1);

    IMGUI_CHECKVERSION();
    ImGui::CreateContext();
    ImGuiIO &io = ImGui::GetIO();
    io.IniFilename = nullptr;
    ImFont *body = nullptr;
    ImFont *mono = nullptr;
    if (std::filesystem::exists("/System/Library/Fonts/Supplemental/Arial.ttf"))
        body = io.Fonts->AddFontFromFileTTF("/System/Library/Fonts/Supplemental/Arial.ttf",
                                            18.0f);
    if (std::filesystem::exists("/System/Library/Fonts/SFNSMono.ttf"))
        mono = io.Fonts->AddFontFromFileTTF("/System/Library/Fonts/SFNSMono.ttf", 15.0f);
    if (body == nullptr)
        body = io.Fonts->AddFontDefault();
    if (mono == nullptr)
        mono = body;
    apply_theme();
    ImGui_ImplGlfw_InitForOpenGL(window, true);
    ImGui_ImplOpenGL3_Init("#version 150");

    AppState state;
    state.model = GuiModel();
    if (!options.qas_path.empty()) {
        state.model.qas_path = options.qas_path;
        std::snprintf(state.qas_buffer, sizeof state.qas_buffer, "%s",
                      options.qas_path.c_str());
    }
    if (!options.qvm_path.empty()) {
        state.model.open_qvm(options.qvm_path);
        std::snprintf(state.qvm_buffer, sizeof state.qvm_buffer, "%s",
                      state.model.qvm_path.c_str());
        if (!state.model.qas_path.empty())
            std::snprintf(state.qas_buffer, sizeof state.qas_buffer, "%s",
                          state.model.qas_path.c_str());
        if (options.run)
            state.model.run();
        if (options.roundtrip)
            state.model.verify_roundtrip();
    }
    if (options.tab == "inspector")
        state.active_tab = 1;
    else if (options.tab == "opcodes")
        state.active_tab = 2;
    else
        state.active_tab = 0;

    int frame = 0;
    while (!glfwWindowShouldClose(window)) {
        glfwPollEvents();
        ImGui_ImplOpenGL3_NewFrame();
        ImGui_ImplGlfw_NewFrame();
        ImGui::NewFrame();
        int width = 0, height = 0;
        glfwGetFramebufferSize(window, &width, &height);
        draw_frame(state, static_cast<float>(width), static_cast<float>(height));
        if (state.active_tab == 2) {
            ImGui::SetWindowFocus("Opcode Reference");
        }
        ImGui::Render();
        glViewport(0, 0, width, height);
        glClearColor(0.031f, 0.059f, 0.110f, 1.0f);
        glClear(GL_COLOR_BUFFER_BIT);
        ImGui_ImplOpenGL3_RenderDrawData(ImGui::GetDrawData());
        glfwSwapBuffers(window);
        frame++;
        if (!options.screenshot_path.empty() && frame == 4) {
            glfwMakeContextCurrent(window);
            if (!write_ppm(options.screenshot_path.c_str(), width, height))
                std::fprintf(stderr, "igi1vm-gui: could not write screenshot\n");
            glfwSetWindowShouldClose(window, GLFW_TRUE);
        } else if (options.screenshot_path.empty() && options.hidden) {
            glfwSetWindowShouldClose(window, GLFW_TRUE);
        }
    }

    ImGui_ImplOpenGL3_Shutdown();
    ImGui_ImplGlfw_Shutdown();
    ImGui::DestroyContext();
    glfwDestroyWindow(window);
    glfwTerminate();
    return 0;
}
