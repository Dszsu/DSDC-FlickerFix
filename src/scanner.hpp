#pragma once
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <cstdint>
#include <cstddef>
#include <vector>

namespace dsfix {

struct PeSection {
    char     name[9] = {};
    uint32_t va      = 0;
    uint32_t vsize   = 0;
    uint32_t rawPtr  = 0;
    uint32_t rawSize = 0;
};

struct DecimaClassInfo {
    uintptr_t strRva    = 0;
    uintptr_t rttiRva   = 0;
    uintptr_t ctorRva   = 0;
    uintptr_t dtorRva   = 0;
    uintptr_t vtableRva = 0;
    uintptr_t propTableRva = 0;
};

struct PdataEntry {
    uint32_t begin  = 0;
    uint32_t end    = 0;
    uint32_t unwind = 0;
};

// Lightweight PE image view that supports BOTH:
//   - Live in-memory modules (mapped at VA = base + rva)
//   - Raw PE files loaded from disk (for offline resolver unit tests)
class PeImage {
public:
    bool InitFromLoadedModule(uintptr_t moduleBase);
    bool InitFromFileBuffer(const uint8_t* data, size_t size);

    bool IsValid() const { return m_valid; }
    uintptr_t ImageBase() const { return m_imageBase; }
    uint32_t  ImageSize() const { return m_imageSize; }

    const PeSection* FindSection(const char* name) const;
    const uint8_t*   RvaToPtr(uintptr_t rva, size_t minBytes = 1) const;

    bool IsInSection(const PeSection& sec, uintptr_t rva) const {
        return rva >= sec.va && rva < static_cast<uintptr_t>(sec.va) + sec.vsize;
    }
    bool IsCodeVa(uintptr_t va) const;
    bool IsRdataVa(uintptr_t va) const;

    // Function boundary lookup via .pdata (follows UNW_FLAG_CHAININFO)
    bool FindFunctionBounds(uintptr_t rva, uintptr_t* outBegin, uintptr_t* outEnd) const;

    // Exact NUL-terminated ASCII string lookup in .rdata (returns all matches)
    std::vector<uintptr_t> FindStringRvas(const char* str) const;

    // Aligned 8-byte pointer scan in a section
    std::vector<uintptr_t> FindPointerRefs(const PeSection& sec, uintptr_t targetVa) const;

    // RIP-relative LEA scan in .text: [48|4C] 8D [05|0D|15|1D|25|2D|35|3D] disp32
    std::vector<uintptr_t> FindRipLeaRefs(uintptr_t targetRva) const;

    // Find all unique function starts in .text that contain a direct E8 rel32 call to targetRva
    std::vector<uintptr_t> FindDirectCallers(uintptr_t targetRva) const;

    // Decima RTTI resolver: className -> RTTI struct, ctor/dtor, primary vtable, property table
    bool ResolveDecimaClass(const char* className, DecimaClassInfo* out) const;

    // Decima RTTI property offset lookup (stride 0x38: +0x08 offset, +0x10 name_va)
    bool FindRttiPropertyOffset(uintptr_t propTableRva, const char* propName, uint32_t* outOffset) const;

    // NGX global pointer resolver: "NVSDK_NGX_D3D12_*" -> mov [rip+disp], rax target RVA
    bool ResolveNgxGlobalPtr(const char* exportName, uintptr_t* outGlobalRva) const;

    // Validate that a candidate pointer looks like a real vtable (first `minCodeSlots` entries in .text)
    bool LooksLikeVTable(uintptr_t rva, size_t minCodeSlots = 3) const;

    // Extract the first valid vtable referenced by LEA reg, [rip+disp] inside [fnRva, fnEnd)
    bool ExtractPrimaryVTableFromFunc(uintptr_t fnRva, uintptr_t* outVtableRva) const;

    // Find all vtable slots in .rdata referencing a function RVA
    std::vector<uintptr_t> FindVTableSlotsForFunc(uintptr_t fnRva) const;

private:
    bool ParseHeaders(const uint8_t* base, size_t maxSize, bool isMapped);
    void BuildPdataIndex();

    const uint8_t*          m_base      = nullptr;
    size_t                  m_bufSize   = 0;
    uintptr_t               m_imageBase = 0;
    uint32_t                m_imageSize = 0;
    uint32_t                m_excRva    = 0;
    uint32_t                m_excSize   = 0;
    bool                    m_mapped    = true;
    bool                    m_valid     = false;
    std::vector<PeSection>  m_sections;
    const PeSection*        m_text      = nullptr;
    const PeSection*        m_rdata     = nullptr;
    const PeSection*        m_data      = nullptr;
    std::vector<PdataEntry> m_pdata;
};

} // namespace dsfix
