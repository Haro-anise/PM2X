#pragma once

#include "pm2/ui_layout_snapshot.hpp"

#include <ostream>
#include <string_view>
#include <cstdint>

namespace pm2 {

// Actual PM2X-owned input geometry, never an original PC-98 reference trace.
// Caller records only after render success; does not read/change game state.
inline void writeUiGeometryTrace(std::ostream& out,
                                 const Pm2UiLayoutSnapshot& snapshot,
                                 std::string_view sourceProgram,
                                 std::uint64_t frameId = 0) {
    const auto escaped = [](std::ostream& dst, std::string_view source) {
        dst << '"';
        constexpr char digits[] = "0123456789abcdef";
        for (unsigned char ch : source) {
            switch (ch) {
            case '"': dst << "\\\""; break;
            case '\\': dst << "\\\\"; break;
            case '\n': dst << "\\n"; break;
            case '\r': dst << "\\r"; break;
            case '\t': dst << "\\t"; break;
            default:
                if (ch < 0x20U) {
                    dst << "\\u00" << digits[ch >> 4U] << digits[ch & 15U];
                } else dst << static_cast<char>(ch);
            }
        }
        dst << '"';
    };
    for (const auto& target : snapshot.focus_targets) {
        out << "{\"provenance\":\"PM2X_TRACE\",\"semantic_id\":";
        const auto screen = toString(snapshot.surface);
        out << '"' << "focus." << screen << '.' << target.semantic_id << '"';
        out << ",\"screen_id\":"; escaped(out,screen);
        out << ",\"source_program\":"; escaped(out,sourceProgram);
        if (frameId != 0) out << ",\"frame_id\":" << frameId;
        // Important: a snapshot's evidence tag is *not* a verified ASM
        // source_callsite_id, nor is UI navigation order a draw ordinal.
        out << ",\"source_callsite_id\":\"UNKNOWN\",\"operation\":\"FOCUS_TARGET\"";
        out << ",\"rect\":\"UNKNOWN\",\"clip_rect\":\"UNKNOWN\"";
        out << ",\"focus_rect\":[" << target.bounds.x << ',' << target.bounds.y << ','
            << target.bounds.width << ',' << target.bounds.height << ']';
        out << ",\"hit_rect\":[" << target.bounds.x << ',' << target.bounds.y << ','
            << target.bounds.width << ',' << target.bounds.height << ']';
        out << ",\"palette_record\":\"UNKNOWN\",\"scroll_state\":\"UNKNOWN\"";
        out << ",\"wait_state\":\"UNKNOWN\",\"layer\":\"UNKNOWN\"";
        out << ",\"alpha_mask\":\"UNKNOWN\",\"resource_semantic_id\":\"UNKNOWN\"";
        out << ",\"text_sha256\":\"UNKNOWN\",\"draw_ordinal\":\"UNKNOWN\"";
        out << ",\"source_step_revision\":" << snapshot.source_step_revision;
        out << ",\"layout_generation\":" << snapshot.layout_generation;
        out << ",\"selected_semantic_id\":" << snapshot.selected_semantic_id;
        out << ",\"target_enabled\":" << (target.enabled ? "true" : "false");
        out << ",\"source_evidence_tag\":"; escaped(out,snapshot.source_evidence_tag);
        out << ",\"layout_token\":"; escaped(out,snapshot.layout_token);
        out << "}\n";
    }
}

} // namespace pm2
