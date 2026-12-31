#include "scanner.hpp"
#include <algorithm>
#include <cstring>

namespace dsfix {

bool PeImage::InitFromLoadedModule(uintptr_t moduleBase) {
    m_valid = false;
    if (!moduleBase) return false;
    __try {
        return ParseHeaders(reinterpret_cast<const uint8_t*>(moduleBase), 0, true);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        m_valid = false;
        return false;
    }
}

bool PeImage::InitFromFileBuffer(const uint8_t* data, size_t size) {
    m_valid = false;
    if (!data || size < 0x1000) return false;
    return ParseHeaders(data, size, false);
}

bool PeImage::ParseHeaders(const uint8_t* base, size_t maxSize, bool isMapped) {
    m_base = base;
    m_bufSize = maxSize;
    m_mapped = isMapped;
    m_sections.clear();
    m_text = m_rdata = m_data = nullptr;
    m_pdata.clear();

    const auto* dos = reinterpret_cast<const IMAGE_DOS_HEADER*>(base);
    if (dos->e_magic != IMAGE_DOS_SIGNATURE) return false;
    if (dos->e_lfanew <= 0 || dos->e_lfanew > 0x10000) return false;

    const auto* nt = reinterpret_cast<const IMAGE_NT_HEADERS64*>(base + dos->e_lfanew);
    if (nt->Signature != IMAGE_NT_SIGNATURE) return false;
    if (nt->OptionalHeader.Magic != IMAGE_NT_OPTIONAL_HDR64_MAGIC) return false;

    m_imageBase = isMapped ? reinterpret_cast<uintptr_t>(base) : static_cast<uintptr_t>(nt->OptionalHeader.ImageBase);
    m_imageSize = nt->OptionalHeader.SizeOfImage;

    const auto& excDir = nt->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_EXCEPTION];
    m_excRva  = excDir.VirtualAddress;
    m_excSize = excDir.Size;

    const auto* secHdr = IMAGE_FIRST_SECTION(nt);
    for (WORD i = 0; i < nt->FileHeader.NumberOfSections; ++i) {
        PeSection s;
        memcpy(s.name, secHdr[i].Name, 8);
        s.name[8] = '\0';
        s.va      = secHdr[i].VirtualAddress;
        s.vsize   = secHdr[i].Misc.VirtualSize ? secHdr[i].Misc.VirtualSize : secHdr[i].SizeOfRawData;
        s.rawPtr  = secHdr[i].PointerToRawData;
        s.rawSize = secHdr[i].SizeOfRawData;
        m_sections.push_back(s);
    }

    m_text  = FindSection(".text");
    m_rdata = FindSection(".rdata");
    m_data  = FindSection(".data");
    if (!m_text || !m_rdata || !m_data) return false;

    BuildPdataIndex();
    m_valid = true;
    return true;
}

const PeSection* PeImage::FindSection(const char* name) const {
    for (const auto& s : m_sections) {
        if (strcmp(s.name, name) == 0) return &s;
    }
    return nullptr;
}

const uint8_t* PeImage::RvaToPtr(uintptr_t rva, size_t minBytes) const {
    if (!m_base) return nullptr;
    if (m_mapped) {
        if (rva + minBytes > m_imageSize) return nullptr;
        return m_base + rva;
    }
    for (const auto& s : m_sections) {
        if (rva >= s.va && rva < static_cast<uintptr_t>(s.va) + s.rawSize) {
            size_t off = static_cast<size_t>(s.rawPtr) + static_cast<size_t>(rva - s.va);
            if (off + minBytes <= m_bufSize && (rva - s.va) + minBytes <= s.rawSize) {
                return m_base + off;
            }
            return nullptr;
        }
    }
    return nullptr;
}

bool PeImage::IsCodeVa(uintptr_t va) const {
    if (!m_text || va < m_imageBase) return false;
    return IsInSection(*m_text, va - m_imageBase);
}

bool PeImage::IsRdataVa(uintptr_t va) const {
    if (!m_rdata || va < m_imageBase) return false;
    return IsInSection(*m_rdata, va - m_imageBase);
}

void PeImage::BuildPdataIndex() {
    if (!m_excRva || m_excSize < 12) return;
    size_t cnt = m_excSize / 12;
    const uint8_t* ptr = RvaToPtr(m_excRva, cnt * 12);
    if (!ptr) return;

    m_pdata.reserve(cnt);
    for (size_t i = 0; i < cnt; ++i) {
        PdataEntry e;
        memcpy(&e, ptr + i * 12, 12);
        if (e.begin != 0 && e.end > e.begin) {
            m_pdata.push_back(e);
        }
    }
    std::sort(m_pdata.begin(), m_pdata.end(), [](const PdataEntry& a, const PdataEntry& b) {
        return a.begin < b.begin;
    });
}

bool PeImage::FindFunctionBounds(uintptr_t rva, uintptr_t* outBegin, uintptr_t* outEnd) const {
    if (m_pdata.empty()) return false;
    uintptr_t cur = rva;
    for (int depth = 0; depth < 8; ++depth) {
        auto it = std::upper_bound(m_pdata.begin(), m_pdata.end(), cur,
            [](uintptr_t val, const PdataEntry& e) { return val < e.begin; });
        if (it == m_pdata.begin()) return false;
        --it;
        if (cur < it->begin || cur >= it->end) return false;

        // Follow UNW_FLAG_CHAININFO (bit 2 of unwindInfo.Flags)
        const uint8_t* uw = RvaToPtr(it->unwind, 4);
        if (uw && ((uw[0] >> 3) & 0x4) != 0) {
            uint8_t codeCnt = uw[2];
            size_t chainOff = 4 + ((static_cast<size_t>(codeCnt) + 1) & ~static_cast<size_t>(1)) * 2;
            const uint8_t* chain = RvaToPtr(it->unwind + chainOff, 12);
            if (chain) {
                uint32_t cb = 0;
                memcpy(&cb, chain, 4);
                if (cb != 0 && cb != cur) {
                    cur = cb;
                    continue;
                }
            }
        }
        if (outBegin) *outBegin = it->begin;
        if (outEnd)   *outEnd   = it->end;
        return true;
    }
    return false;
}

std::vector<uintptr_t> PeImage::FindStringRvas(const char* str) const {
    std::vector<uintptr_t> out;
    if (!m_rdata || !str) return out;
    size_t len = strlen(str);
    if (len == 0) return out;
    size_t scanSize = m_mapped ? m_rdata->vsize : m_rdata->rawSize;
    const uint8_t* p = RvaToPtr(m_rdata->va, scanSize);
    if (!p || scanSize <= len) return out;

    for (size_t i = 0; i + len < scanSize; ++i) {
        if (p[i] == static_cast<uint8_t>(str[0]) &&
            p[i + len] == 0 &&
            (i == 0 || p[i - 1] == 0) &&
            memcmp(p + i, str, len) == 0) {
            out.push_back(m_rdata->va + i);
        }
    }
    return out;
}

std::vector<uintptr_t> PeImage::FindPointerRefs(const PeSection& sec, uintptr_t targetVa) const {
    std::vector<uintptr_t> out;
    size_t scanSize = m_mapped ? (std::min)(sec.vsize, sec.rawSize) : sec.rawSize;
    if (scanSize == 0) scanSize = sec.vsize;
    const uint8_t* p = RvaToPtr(sec.va, scanSize);
    if (!p || scanSize < 8) return out;

    size_t limit = scanSize & ~static_cast<size_t>(7);
    for (size_t i = 0; i < limit; i += 8) {
        uintptr_t val = 0;
        memcpy(&val, p + i, 8);
        if (val == targetVa) {
            out.push_back(sec.va + i);
        }
    }
    return out;
}

std::vector<uintptr_t> PeImage::FindRipLeaRefs(uintptr_t targetRva) const {
    std::vector<uintptr_t> out;
    if (!m_text) return out;
    size_t scanSize = m_mapped ? m_text->vsize : m_text->rawSize;
    const uint8_t* p = RvaToPtr(m_text->va, scanSize);
    if (!p || scanSize < 7) return out;

    for (size_t i = 0; i + 7 <= scanSize; ++i) {
        if (p[i + 1] != 0x8D) continue;
        uint8_t rex = p[i];
        if (rex != 0x48 && rex != 0x4C) continue;
        uint8_t modrm = p[i + 2];
        if ((modrm & 0xC7) != 0x05) continue; // RIP-relative [rip+disp32]

        int32_t disp = 0;
        memcpy(&disp, p + i + 3, 4);
        intptr_t tgt = static_cast<intptr_t>(m_text->va + i + 7) + disp;
        if (tgt == static_cast<intptr_t>(targetRva)) {
            out.push_back(m_text->va + i);
        }
    }
    return out;
}

std::vector<uintptr_t> PeImage::FindDirectCallers(uintptr_t targetRva) const {
    std::vector<uintptr_t> out;
    if (!m_text) return out;
    size_t scanSize = m_mapped ? m_text->vsize : m_text->rawSize;
    const uint8_t* p = RvaToPtr(m_text->va, scanSize);
    if (!p || scanSize < 5) return out;

    for (size_t i = 0; i + 5 <= scanSize; ++i) {
        if (p[i] != 0xE8) continue;
        int32_t disp = 0;
        memcpy(&disp, p + i + 1, 4);
        intptr_t tgt = static_cast<intptr_t>(m_text->va + i + 5) + disp;
        if (tgt == static_cast<intptr_t>(targetRva)) {
            uintptr_t fnStart = 0;
            if (FindFunctionBounds(m_text->va + i, &fnStart, nullptr)) {
                out.push_back(fnStart);
            }
        }
    }
    std::sort(out.begin(), out.end());
    out.erase(std::unique(out.begin(), out.end()), out.end());
    return out;
}

bool PeImage::LooksLikeVTable(uintptr_t rva, size_t minCodeSlots) const {
    if (!m_rdata || !IsInSection(*m_rdata, rva)) return false;
    for (size_t i = 0; i < minCodeSlots; ++i) {
        const uint8_t* p = RvaToPtr(rva + i * 8, 8);
        if (!p) return false;
        uintptr_t fnVa = 0;
        memcpy(&fnVa, p, 8);
        if (!IsCodeVa(fnVa)) return false;
    }
    return true;
}

bool PeImage::ExtractPrimaryVTableFromFunc(uintptr_t fnRva, uintptr_t* outVtableRva) const {
    uintptr_t fnBegin = fnRva;
    uintptr_t fnEnd = fnRva + 0x100;
    if (!FindFunctionBounds(fnRva, &fnBegin, &fnEnd)) {
        // Leaf constructor without .pdata entry: stop at first RET/INT3 after a sane window
        fnBegin = fnRva;
        fnEnd = fnRva + 0x80;
    }
    if (fnEnd > fnBegin + 0x200) fnEnd = fnBegin + 0x200;

    size_t len = fnEnd - fnBegin;
    const uint8_t* p = RvaToPtr(fnBegin, len);
    if (!p) return false;

    for (size_t i = 0; i + 7 <= len; ++i) {
        if ((p[i] == 0x48 || p[i] == 0x4C) && p[i + 1] == 0x8D && (p[i + 2] & 0xC7) == 0x05) {
            int32_t disp = 0;
            memcpy(&disp, p + i + 3, 4);
            intptr_t tgt = static_cast<intptr_t>(fnBegin + i + 7) + disp;
            if (tgt > 0 && LooksLikeVTable(static_cast<uintptr_t>(tgt), 3)) {
                if (outVtableRva) *outVtableRva = static_cast<uintptr_t>(tgt);
                return true;
            }
        }
        if (fnBegin == fnRva && i > 0 && p[i] == 0xCC) break;
    }
    return false;
}

bool PeImage::ResolveDecimaClass(const char* className, DecimaClassInfo* out) const {
    if (!m_valid || !m_data || !className || !out) return false;
    auto strRvas = FindStringRvas(className);
    for (uintptr_t sr : strRvas) {
        auto nameRefs = FindPointerRefs(*m_data, m_imageBase + sr);
        for (uintptr_t nameFieldRva : nameRefs) {
            if (nameFieldRva < 0x40) continue;
            uintptr_t tiRva = nameFieldRva - 0x40;
            const uint8_t* tiPtr = RvaToPtr(tiRva, 0x70);
            if (!tiPtr) continue;

            uintptr_t ctorVa = 0, dtorVa = 0, propVa = 0;
            memcpy(&ctorVa, tiPtr + 0x20, 8);
            memcpy(&dtorVa, tiPtr + 0x28, 8);
            memcpy(&propVa, tiPtr + 0x68, 8);

            if (!IsCodeVa(ctorVa)) continue;
            uintptr_t ctorRva = ctorVa - m_imageBase;

            uintptr_t vtRva = 0;
            if (!ExtractPrimaryVTableFromFunc(ctorRva, &vtRva)) {
                // Follow direct E8/E9 helper call inside wrapper ctor (e.g. FlickerLight::ctor -> init)
                const uint8_t* cb = RvaToPtr(ctorRva, 0x60);
                if (cb) {
                    for (size_t i = 0; i + 5 <= 0x60; ++i) {
                        if (cb[i] == 0xE8 || cb[i] == 0xE9) {
                            int32_t disp = 0;
                            memcpy(&disp, cb + i + 1, 4);
                            intptr_t tgt = static_cast<intptr_t>(ctorRva + i + 5) + disp;
                            if (tgt > 0 && IsInSection(*m_text, static_cast<uintptr_t>(tgt))) {
                                if (ExtractPrimaryVTableFromFunc(static_cast<uintptr_t>(tgt), &vtRva))
                                    break;
                            }
                        }
                        if (cb[i] == 0xCC) break;
                    }
                }
            }
            if (vtRva == 0) continue;

            out->strRva       = sr;
            out->rttiRva      = tiRva;
            out->ctorRva      = ctorRva;
            out->dtorRva      = IsCodeVa(dtorVa) ? (dtorVa - m_imageBase) : 0;
            out->vtableRva    = vtRva;
            out->propTableRva = (propVa >= m_imageBase && IsInSection(*m_data, propVa - m_imageBase))
                                ? (propVa - m_imageBase) : 0;
            return true;
        }
    }
    return false;
}

bool PeImage::FindRttiPropertyOffset(uintptr_t propTableRva, const char* propName, uint32_t* outOffset) const {
    if (!propTableRva || !propName || !outOffset) return false;
    // Decima RTTI property entry stride is 0x38:
    //   +0x00: type pointer
    //   +0x08: field offset (uint64)
    //   +0x10: ASCII property name pointer (in .rdata)
    for (size_t i = 0; i < 64; ++i) {
        const uint8_t* ent = RvaToPtr(propTableRva + i * 0x38, 0x38);
        if (!ent) break;
        uint64_t offset = 0;
        uintptr_t nameVa = 0;
        memcpy(&offset, ent + 0x08, 8);
        memcpy(&nameVa, ent + 0x10, 8);
        if (nameVa == 0 || !IsRdataVa(nameVa)) break;
        if (offset > 0x400) continue; // skip inherited/category sentinel entries

        const uint8_t* s = RvaToPtr(nameVa - m_imageBase, 1);
        if (!s) break;
        size_t len = strlen(propName);
        const uint8_t* sEnd = RvaToPtr(nameVa - m_imageBase, len + 1);
        if (sEnd && memcmp(sEnd, propName, len + 1) == 0) {
            *outOffset = static_cast<uint32_t>(offset);
            return true;
        }
    }
    return false;
}

bool PeImage::ResolveNgxGlobalPtr(const char* exportName, uintptr_t* outGlobalRva) const {
    if (!m_valid || !exportName || !outGlobalRva || !m_data) return false;
    auto strRvas = FindStringRvas(exportName);
    for (uintptr_t sr : strRvas) {
        auto refs = FindRipLeaRefs(sr);
        for (uintptr_t r : refs) {
            // Pattern in NVIDIA NGX static D3D12 SDK loader:
            //   lea rdx, [rip + "NVSDK_NGX_D3D12_..."]
            //   mov rcx, reg
            //   call GetProcAddress_thunk
            //   mov qword ptr [rip + g_fnPtr], rax   ; 48 89 05 disp32
            const uint8_t* code = RvaToPtr(r, 0x28);
            if (!code) continue;
            for (size_t i = 7; i + 7 <= 0x28; ++i) {
                if (code[i] == 0x48 && code[i + 1] == 0x89 && code[i + 2] == 0x05) {
                    int32_t disp = 0;
                    memcpy(&disp, code + i + 3, 4);
                    intptr_t tgt = static_cast<intptr_t>(r + i + 7) + disp;
                    if (tgt > 0 && IsInSection(*m_data, static_cast<uintptr_t>(tgt))) {
                        *outGlobalRva = static_cast<uintptr_t>(tgt);
                        return true;
                    }
                }
            }
        }
    }
    return false;
}

std::vector<uintptr_t> PeImage::FindVTableSlotsForFunc(uintptr_t fnRva) const {
    if (!m_rdata) return {};
    return FindPointerRefs(*m_rdata, m_imageBase + fnRva);
}

} // namespace dsfix
