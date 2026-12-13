#pragma once
#include <cstdint>
#include <string>
#include <string_view>

namespace BoxImpostor::AtlasRevision
{
    struct Files { std::string color, depth, fillColor, fillDepth, material, surface, packedDepth, sunShadow, ownership; };
    inline Files Names(uint32_t revision)
    {
        const auto suffix = revision ? "_" + std::to_string(revision) : std::string{};
        return {"Color" + suffix + ".tga", "NormalDepth" + suffix + ".dds",
            "FillColor" + suffix + ".tga", "FillNormalDepth" + suffix + ".dds", "Impostor"+suffix+".material", "Surface"+suffix+".obj", "PackedDepth"+suffix+".dds", "SunShadow"+suffix+".dds", "CaptureOwnership"+suffix+".dds"};
    }
    inline std::string MaterialProduct(uint32_t revision)
    {
        const auto source=Names(revision).material;
        return source.substr(0,source.size()-9)+".azmaterial";
    }
    // Atom's material JSON builder imports values larger than INT32_MAX
    // as zero, even though the property is declared UInt. Keep new numeric
    // revision IDs within the range the builder actually preserves.
    constexpr uint32_t MaxMaterialRevision=0x7fffffffu;
    inline uint32_t FromHash(uint32_t hash)
    {
        const uint32_t revision=hash&MaxMaterialRevision;
        return revision?revision:1u;
    }
    inline bool IsImmutableProduct(std::string_view path,uint32_t revision)
    {
        if(!revision)return false;
        const auto name=path.substr(path.find_last_of("/\\")==std::string_view::npos?0:path.find_last_of("/\\")+1);
        const auto expected=MaterialProduct(revision);
        if(name.size()!=expected.size())return false;
        const auto lower=[](char c){return (c>='A'&&c<='Z')?char(c+'a'-'A'):c;};
        for(size_t i=0;i<name.size();++i)if(lower(name[i])!=lower(expected[i]))return false;
        return true;
    }
    inline bool Matches(uint32_t expected, uint32_t actual)
    {
        // Saved bakes made before revision tracking remain loadable.
        return expected == 0 || expected == actual;
    }
    inline bool MatchesImported(uint32_t expected,uint32_t actual,bool immutableProduct)
    {
        // Recover existing high-ID bakes only when the generation-specific
        // material filename matches exactly. The caller must additionally
        // validate every required image reference against that revision.
        return Matches(expected,actual)||(immutableProduct&&expected>MaxMaterialRevision&&actual==0);
    }
    inline bool IsGeneratedFile(std::string_view name)
    {
        if(name=="CachedSunShadow.json" || name=="CaptureOwnership.json") return true;
        if (name == "Color.tga" || name == "NormalDepth.dds" || name == "NormalDepth.dds.assetinfo" || name=="Impostor.material") return true;
        const auto numbered = [name](std::string_view prefix, std::string_view suffix)
        {
            if (name.size() <= prefix.size()+suffix.size() || name.substr(0,prefix.size()) != prefix ||
                name.substr(name.size()-suffix.size()) != suffix) return false;
            for (const char c : name.substr(prefix.size(), name.size()-prefix.size()-suffix.size()))
                if (c<'0' || c>'9') return false;
            return true;
        };
        return numbered("CaptureOwnership_", ".dds") || numbered("CaptureOwnership_", ".dds.assetinfo") || numbered("Color_", ".tga") || numbered("Color_", ".tga.assetinfo") || numbered("NormalDepth_", ".dds") ||
            numbered("NormalDepth_", ".dds.assetinfo") || numbered("FillColor_", ".tga") ||
            numbered("FillNormalDepth_", ".dds") || numbered("FillNormalDepth_", ".dds.assetinfo") || numbered("Impostor_", ".material") ||
            numbered("Surface_", ".obj") || numbered("PackedDepth_", ".dds") || numbered("PackedDepth_", ".dds.assetinfo") || numbered("SunShadow_", ".dds") || numbered("SunShadow_", ".dds.assetinfo");
    }
    inline bool IsObsoleteRevisionFile(std::string_view name,uint32_t committedRevision)
    {
        // Metadata, public material and user-authored files are not revisions.
        if(!committedRevision || name.find('_')==std::string_view::npos || !IsGeneratedFile(name))return false;
        const auto f=Names(committedRevision);
        for(const auto& current:{f.color,f.depth,f.fillColor,f.fillDepth,f.material,f.surface,f.packedDepth,f.sunShadow,f.ownership})
            if(name==current || name==current+".assetinfo")return false;
        return true;
    }

}
