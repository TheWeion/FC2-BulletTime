// compile_shader.exe <in.hlsl> <out.h> <name>: a ps_2_0 shader's bytecode as a C array.
#include <windows.h>

#include <d3dcompiler.h>

#include <cstdio>
#include <iterator>
#include <fstream>
#include <string>

int main(int argc, char** argv) {
    if (argc != 4) {
        return 2;
    }
    std::ifstream in(argv[1], std::ios::binary);
    const std::string source{std::istreambuf_iterator<char>(in), {}};
    ID3DBlob* code = nullptr;
    ID3DBlob* errors = nullptr;
    if (FAILED(D3DCompile(source.data(), source.size(), argv[1], nullptr, nullptr, "main", "ps_2_0",
                          D3DCOMPILE_OPTIMIZATION_LEVEL3, 0, &code, &errors))) {
        std::fprintf(stderr, "%s\n", errors ? static_cast<const char*>(errors->GetBufferPointer()) : "failed");
        return 1;
    }
    std::ofstream out(argv[2]);
    out << "// Generated from slow.hlsl by tools/compile_shaders.sh.\n#pragma once\n\n#include <cstdint>\n\n"
        << "inline constexpr uint32_t " << argv[3] << "[] = {";
    const auto* words = static_cast<const unsigned*>(code->GetBufferPointer());
    for (size_t i = 0; i < code->GetBufferSize() / 4; i++) {
        char word[16];
        std::snprintf(word, sizeof(word), "0x%08X,", words[i]);
        out << (i % 8 == 0 ? "\n    " : " ") << word;
    }
    out << "\n};\n";
    std::printf("%u bytes\n", static_cast<unsigned>(code->GetBufferSize()));
    return 0;
}
