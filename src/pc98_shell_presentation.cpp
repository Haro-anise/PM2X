#include "pm2/presentation.hpp"
#include "pm2/pc98_disk_raster.hpp"
#include "pm2/pc98_video_presenter.hpp"
#include "pm2/pc98_resource_catalog.hpp"
#include "pm2/pc98_layout.hpp"
#include "pm2/pc98_palette.hpp"
#include "pm2/pc98_video_wid.hpp"
#include "pm2/pt1.hpp"
#include "pm2/resource_provider.hpp"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdio>
#include <string>
#include <string_view>
#include <stdexcept>
#include <vector>

namespace pm2 {
namespace {

void makeSolid(Image& image, std::uint8_t r, std::uint8_t g,
               std::uint8_t b) {
    image.width = 640;
    image.height = 480;
    image.pixels.resize(640U * 480U * 4U);
    for (std::size_t offset = 0; offset < image.pixels.size(); offset += 4U) {
        image.pixels[offset] = r;
        image.pixels[offset + 1U] = g;
        image.pixels[offset + 2U] = b;
        image.pixels[offset + 3U] = 255U;
    }
}

void pixel(Image& image, int x, int y, std::uint8_t r, std::uint8_t g,
           std::uint8_t b) {
    if (!image.valid() || x < 0 || y < 0 ||
        x >= static_cast<int>(image.width) ||
        y >= static_cast<int>(image.height)) return;
    const auto offset = (static_cast<std::size_t>(y) * image.width +
                         static_cast<std::size_t>(x)) * 4U;
    image.pixels[offset] = r;
    image.pixels[offset + 1U] = g;
    image.pixels[offset + 2U] = b;
    image.pixels[offset + 3U] = 255U;
}

void appendError(std::string& error, std::string_view message) {
    if (message.empty()) return;
    if (!error.empty()) error += "; ";
    error += message;
}

void copyImage(Image& dst, const Image& src, int dx, int dy) {
    if (!dst.valid() || !src.valid()) return;
    for (int sy = 0; sy < static_cast<int>(src.height); ++sy) {
        const int yy = dy + sy;
        if (yy < 0 || yy >= static_cast<int>(dst.height)) continue;
        for (int sx = 0; sx < static_cast<int>(src.width); ++sx) {
            const int xx = dx + sx;
            if (xx < 0 || xx >= static_cast<int>(dst.width)) continue;
            const auto sp = (static_cast<std::size_t>(sy) * src.width +
                             static_cast<std::size_t>(sx)) * 4U;
            const auto dp = (static_cast<std::size_t>(yy) * dst.width +
                             static_cast<std::size_t>(xx)) * 4U;
            for (std::size_t c = 0; c < 4; ++c) dst.pixels[dp + c] = src.pixels[sp + c];
        }
    }
}

std::string slotName(const RetailDiskSlotState& slot) {
    if (slot.nameBuffer.empty()) return {};
    // WIDDATSL::EDIT_GIRL_NAME copies both fields up to the first
    // byte <= ASCII space and joins them with the original SJIS middle dot.
    const auto field = [&](std::size_t offset) {
        std::string text;
        for (std::size_t i = offset; i < offset + 18U && i < slot.nameBuffer.size(); ++i) {
            const auto ch = static_cast<unsigned char>(slot.nameBuffer[i]);
            if (ch <= 0x20U) break;
            text.push_back(static_cast<char>(ch));
        }
        return text;
    };
    if (slot.nameBuffer.size() < 40U) return field(0);
    return (field(0) + "\x81\x45" + field(20)).substr(0, 20);
}

std::string slotDate(const RetailDiskSlotState& slot) {
    if (slot.year == 0 || slot.weekday < 0 || slot.weekday >= 7) return {};
    static constexpr const char* kWeekdays[]{
        "Sun", "Mon", "Tue", "Wed", "Thu", "Fri", "Sat"};
    char text[48]{};
    std::snprintf(text, sizeof(text), "%4d/%2d/%2d(%s)",
                  slot.year, slot.month, slot.day, kWeekdays[slot.weekday]);
    return text;
}

void indexedPixel(RetailBackgroundState& image, int x, int y,
                  const Pc98PaletteTable&, int colorIndex) {
    if (x < 0 || y < 0 || x >= image.width || y >= image.height) return;
    const auto at = static_cast<std::size_t>(y) * image.width + x;
    image.indexedPixels[at] = static_cast<std::uint8_t>(colorIndex & 15);
    image.alpha[at] = 255;
}

void indexedHorizontal(RetailBackgroundState& image, int x, int y, int width, int height,
                       const Pc98PaletteTable& palette, int colorIndex) {
    for (int row = 0; row < height; ++row) {
        for (int column = 0; column < width; ++column)
            indexedPixel(image, x + column, y + row, palette, colorIndex);
    }
}

void indexedVertical(RetailBackgroundState& image, int x, int y, int width, int height,
                     const Pc98PaletteTable& palette, int colorIndex) {
    for (int row = 0; row < height; ++row) {
        for (int column = 0; column < width; ++column)
            indexedPixel(image, x + column, y + row, palette, colorIndex);
    }
}

// WID_FLAME_DSKTOOL -> BASE_LDSV_FLM: JI_TEXT, WID_GAWA_3T,
// FXKAZA records 12..15.  The host modal draws over its frozen underlay.
void drawDiskFrame(RetailBackgroundState& image, const Pc98PaletteTable& palette,
                   Pc98GraphByteScanlineAnchor origin, int widthBytes, int height,
                   const Pc98VisualCatalog* visuals) {
    if (height <= 0) return;
    const int left = origin.xBytes * 8, top = origin.yScanline;
    const int width = widthBytes * 8, right = left + width - 1, bottom = top + height - 1;
    for (int y = top; y <= bottom; ++y)
        for (int x = left; x <= right; ++x)
            indexedPixel(image, x, y, palette, ((x-left+y-top)&1) ? 0 : 4);
    constexpr int upper[]{0,14,3,4}, lower[]{14,3,4,0};
    for (int i=0;i<4;++i) {
        indexedHorizontal(image,left,top+i,width,1,palette,upper[i]);
        indexedHorizontal(image,left,bottom-3+i,width,1,palette,lower[i]);
    }
    for (int i=0;i<4;++i) {
        indexedVertical(image,left+i,top+i,1,height-2*i,palette,upper[i]);
        indexedVertical(image,right-i,top+i,1,height-2*i,palette,upper[i == 0 ? 0 : 4-i]);
    }
    if (visuals) for (unsigned i=0;i<4;++i) {
        const auto* part=visuals->hudPart("FXKAZA.PT1",12+i);
        if (!part) continue;
        const int x=(i==0||i==3)?left:right-15, y=i<2?top:bottom-15;
        for (int dy=0;dy<part->height;++dy) for(int dx=0;dx<part->width;++dx) {
            const auto n=static_cast<std::size_t>(dy)*part->width+dx;
            if(part->alpha[n]) indexedPixel(image,x+dx,y+dy,palette,part->indexedPixels[n]);
        }
    }
}

void drawMainDiskGrid(RetailBackgroundState& image, const Pc98PaletteTable& palette) {
    using Layout = Pc98SaveLoadLayout;
    for (int line = 0; line < Layout::mainHorizontalLineCount; ++line) {
        const int y = Layout::mainGridOrigin.y +
                      line * Layout::mainRowStepScanlines;
        for (int stripe = 0; stripe < 4; ++stripe) {
            indexedHorizontal(image, Layout::mainGridOrigin.x, y + stripe,
                              Layout::mainGridWidthPixels, 1, palette,
                              Layout::mainLineColors[stripe]);
        }
    }
    const int verticalY = Layout::mainGridOrigin.y +
                          Layout::mainVerticalStartOffsetScanlines;
    const int verticalHeight = Layout::mainVerticalEndOffsetScanlines -
                               Layout::mainVerticalStartOffsetScanlines + 1;
    for (const int offset : Layout::mainVerticalOffsetsPixels) {
        for (int stripe = 0; stripe < 4; ++stripe) {
            indexedVertical(image, Layout::mainGridOrigin.x + offset + stripe,
                            verticalY, 1, verticalHeight, palette,
                            Layout::mainLineColors[stripe]);
        }
    }
}

void drawSideDiskGrid(RetailBackgroundState& image, const Pc98PaletteTable& palette,
                      int sideMenuLines) {
    using Layout = Pc98SaveLoadLayout;
    if (sideMenuLines <= 0) return;
    const int verticalHeight = Layout::sideVerticalHeight(sideMenuLines);
    indexedVertical(image, Layout::sideGridOrigin.x - 1,
                    Layout::sideGridOrigin.y, 2, verticalHeight, palette,
                    Layout::sideLineColorIndex);
    indexedVertical(image, Layout::sideGridOrigin.x +
                    Layout::sideGridWidthPixels - 1,
                    Layout::sideGridOrigin.y, 2, verticalHeight, palette,
                    Layout::sideLineColorIndex);
    for (int line = 0;
         line < Layout::sideHorizontalLineCount(sideMenuLines); ++line) {
        indexedHorizontal(image, Layout::sideGridOrigin.x,
                          Layout::sideGridOrigin.y +
                              line * Layout::sideRowStepScanlines,
                          Layout::sideGridWidthPixels, 2, palette,
                          Layout::sideLineColorIndex);
    }
}

void drawDiskCursor(RetailBackgroundState& image, const Pc98PaletteTable& palette,
                    Pc98GraphByteScanlineAnchor sourceOrigin,
                    int width, int height) {
    const int x = projectPc98GraphByteX(sourceOrigin.xBytes) - 1;
    const int y = sourceOrigin.yScanline;
    // CURSOLE_PAT: VX2=VX1+WID_CUR_SIZ_DOT_XL (inclusive),
    // lower horizontal starts at y+1+height, not y+height.
    indexedHorizontal(image, x, y, width + 1, 1, palette, 14);
    indexedHorizontal(image, x, y + 1, width + 1, 2, palette, 3);
    indexedHorizontal(image, x, y + height + 1, width + 1, 1, palette, 14);
    indexedHorizontal(image, x, y + height + 2, width + 1, 2, palette, 3);
    indexedHorizontal(image, x, y + height + 4, width + 1, 1, palette, 4);
    indexedVertical(image, x, y + 1, 1, height + 3, palette, 14);
    indexedVertical(image, x + 1, y + 1, 2, height + 1, palette, 3);
    indexedVertical(image, x + width - 2, y + 3, 1, height - 1, palette, 14);
    indexedVertical(image, x + width - 1, y + 1, 2, height + 1, palette, 3);
    indexedVertical(image, x + width + 1, y, 1, height + 5, palette, 4);
}

void drawDiskText(RetailBackgroundState& frame, const Pc98GlyphAtlas* atlas,
                  std::string_view text,
                  Pc98GraphByteScanlineAnchor sourceOrigin,
                  const Pc98PaletteTable&, std::string& error) {
    if (text.empty()) return;
    const auto result = Pc98VideoWid::rasterizeDirectVtxText(
        frame, atlas, text, sourceOrigin.xBytes, sourceOrigin.yScanline,
        0, Pc98SaveLoadLayout::textGlyphColorIndex, 1);
    if (!result.success) appendError(error, result.diagnostic);
}

// Copy only the live TXOPEN/SLCT rectangle: the disk list itself is still
// composed over the frozen host underlay, not present in the guest VRAM.
bool copyLiveRect(RetailBackgroundState& dst, const RetailBackgroundState& src,
                  int xBytes, int y, int widthBytes, int height) {
    if (!src.active || src.width != 640 || src.height != 400 ||
        src.indexedPixels.size() != 640U*400U || src.alpha.size() != 640U*400U ||
        widthBytes <= 0 || height <= 0) return false;
    for (int yy = std::max(0,y); yy < std::min(400,y+height); ++yy)
        for (int xx = std::max(0,xBytes*8); xx < std::min(640,(xBytes+widthBytes)*8); ++xx) {
            const auto at = static_cast<std::size_t>(yy)*640+xx;
            dst.indexedPixels[at] = src.indexedPixels[at];
            dst.alpha[at] = 255;
        }
    return true;
}

} // namespace

// WIDDATSL incremental source operations, not a rebuilt host overlay.
void drawDiskSourceCommand(RetailBackgroundState& page,const RetailDiskState& disk,int command,int slot,const Pc98GlyphAtlas* glyphs,const Pc98VisualCatalog* visuals) {
    using L=Pc98SaveLoadLayout;
    if(page.width!=640||page.height!=400||page.indexedPixels.size()!=640U*400U||page.alpha.size()!=page.indexedPixels.size())return;
    const Pc98PaletteTable unused{};std::string err;
    auto text=[&](std::string_view str,Pc98GraphByteScanlineAnchor pos){drawDiskText(page,glyphs,str,pos,unused,err);};
    page.active=true;
    if(command==2){
        drawDiskFrame(page,unused,L::mainFrameOrigin,L::mainFrameWidthBytes,L::mainFrameHeightScanlines,visuals);
        drawDiskFrame(page,unused,L::sideFrameOrigin,L::sideFrameWidthBytes,disk.sideMenuLines*20+29,visuals);
        drawMainDiskGrid(page,unused);drawSideDiskGrid(page,unused,disk.sideMenuLines);
    }else if(command==6){
        for(size_t i=0;i<disk.headers.size();++i){auto pos=L::headerOrigin;pos.xBytes+=i==1?L::dateOffsetBytes:i==2?L::nameOffsetBytes:0;text(disk.headers[i],pos);}
    }else if(command==5&&slot>=1&&slot<=10){
        const auto& data=disk.slots[slot-1];char num[8]{};std::snprintf(num,sizeof num,"%3d",slot);text(num,L::slotTextOrigin(slot,L::TextField::Number));
        // CLR_1LINE clears date and name, leaving number and grid alone.
        for(auto field:{L::TextField::Date,L::TextField::Name}){const auto pos=L::slotTextOrigin(slot,field);const int width=field==L::TextField::Date?15:20;for(int y=0;y<16;++y)for(int x=0;x<width*8;++x)indexedPixel(page,pos.xBytes*8+x,pos.yScanline+y,unused,((x+y)&1)?0:4);}
        if(data.year!=0){text(slotDate(data),L::slotTextOrigin(slot,L::TextField::Date));text(slotName(data),L::slotTextOrigin(slot,L::TextField::Name));}
    }else if(command==8){
        if(slot>=1&&slot<=10)text(disk.slots[slot-1].message,L::slotTextOrigin(slot,L::TextField::Date));else if(slot>=11&&slot<=10+disk.sideMenuLines&&slot<=21)text(disk.sideMessageAt(slot),L::sideTextOrigin(slot));
    }else if(command==7){
        if(slot>=1&&slot<=10)drawDiskCursor(page,unused,L::slotCursorOrigin(slot),L::mainCursorWidthPixels,L::mainCursorHeightScanlines);
        else if(slot>10&&slot<=10+disk.sideMenuLines){auto pos=L::cancelCursorOrigin();pos.yScanline+=(slot-11)*20;drawDiskCursor(page,unused,pos,L::cancelCursorWidthPixels,L::cancelCursorHeightScanlines);}
    }
}
bool renderLiveDiskPage(const PM2GameStateView& view,int focus,Image& frame,std::string& error){
    auto page=view.background;
    // The source frame owns live XOR focus. Only legacy/unowned raster
    // snapshots require the presentation-only highlight.
    if(!view.sourceSelectorFocusLive&&view.pendingInput==PendingInputKind::Dialog&&view.sourceSelectorOrigin&&view.sourceSelectorTextRasterized&&focus>=0&&focus<static_cast<int>(view.pendingOptions.size())){
        int longest=Pc98SelectorLayout::minimumOptionWidthBytes;for(auto& opt:view.pendingOptions)longest=std::max(longest,static_cast<int>(opt.size()));const auto pos=Pc98SelectorLayout::optionOrigin(*view.sourceSelectorOrigin,focus);Pc98VideoWid::invertSelectorRow(page,Pc98ByteRect{Pc98ByteX{static_cast<unsigned>(pos.xBytes)},static_cast<unsigned>(pos.yScanline),static_cast<unsigned>(longest),19U});
    }
    auto pal=resolve_source_palette(view.palette,view.palette.selectedTarget);applyPc98PaletteOutputMode(pal,view.pc98DisplayMode);Image source;if(!Pc98VideoPresenter::renderSourcePage(page,pal,source,error))return false;makeSolid(frame,0,0,0);copyImage(frame,source,0,40);return true;
}

void HostFrameCache::capture(const HostScreenContext& context, SceneId scene,
                             const Image& frame) {
    if (context.owner() == HostScreenOwner::Modal || !frame.valid()) return;
    if (valid_ && generation_ != context.generation) {
        battleBackdrop_ = {};
        battleBackdropValid_ = false;
    }
    frame_ = frame;
    baseOwner_ = context.owner();
    scene_ = scene;
    generation_ = context.generation;
    valid_ = true;
}

const Image* HostFrameCache::frozenBase(
    const HostScreenContext& context) const noexcept {
    if (!valid_ || context.owner() != HostScreenOwner::Modal ||
        context.generation != generation_ ||
        context.baseOwner != baseOwner_) {
        return nullptr;
    }
    return &frame_;
}

void HostFrameCache::captureBattleBackdrop(const HostScreenContext& context,
                                           const Image& frame) {
    if (context.owner() != HostScreenOwner::MushaField || !frame.valid()) return;
    battleBackdrop_ = frame;
    battleBackdropGeneration_ = context.generation;
    battleBackdropValid_ = true;
}

const Image* HostFrameCache::battleBackdrop(
    const HostScreenContext& context) const noexcept {
    const bool battleOrModalOverBattle =
        context.owner() == HostScreenOwner::Battle ||
        (context.owner() == HostScreenOwner::Modal &&
         context.baseOwner == HostScreenOwner::Battle);
    if (!battleBackdropValid_ || !battleOrModalOverBattle ||
        context.battleReturnOwner != HostScreenOwner::MushaField ||
        context.generation != battleBackdropGeneration_) {
        return nullptr;
    }
    return &battleBackdrop_;
}

void HostFrameCache::invalidate() noexcept {
    frame_ = {};
    battleBackdrop_ = {};
    valid_ = false;
    battleBackdropValid_ = false;
}

bool Pc98TitleArt::valid() const noexcept {
    return background.valid() && background.width == 640 && background.height == 400;
}

bool load_pc98_title_art(const ResourceProvider& resources,
                         Pc98TitleArt& art, std::string& error) {
    art = {};
    error.clear();
    try {
        const auto paletteBytes = resources.read("OPNPALET.PT1");
        const auto paletteFile = ClassicPt1Decoder::decode(
            paletteBytes, "OPNPALET.PT1");
        // OPENING.TXT switches to OPNPALET record 6 immediately before the
        // final OPN07/OPN08 title hold. Keep this palette with the PC-98 title
        // fallback for a title frame when no live source page exists.
        constexpr std::size_t kTitlePaletteRecord = 6U;
        if (paletteFile.parts.size() <= kTitlePaletteRecord ||
            paletteFile.parts[kTitlePaletteRecord].attribute != Pt1Attribute::Binary) {
            error = "PC-98 title palette OPNPALET.PT1 has no retail title record 6";
            return false;
        }
        Pc98PaletteTable palette;
        if (!Pc98ResourceCatalog::decodePalette(
                "OPNPALET.PT1", static_cast<int>(kTitlePaletteRecord), 0,
                paletteFile.parts[kTitlePaletteRecord], palette, error)) {
            return false;
        }

        Pc98PaletteTable selectorPalette;
        constexpr std::size_t kStartSelectorPaletteRecord = 0U;
        if (paletteFile.parts.empty() ||
            paletteFile.parts[kStartSelectorPaletteRecord].attribute !=
                Pt1Attribute::Binary ||
            !Pc98ResourceCatalog::decodePalette(
                "OPNPALET.PT1",
                static_cast<int>(kStartSelectorPaletteRecord), 0,
                paletteFile.parts[kStartSelectorPaletteRecord],
                selectorPalette, error)) {
            error = "PC-98 startup selector palette OPNPALET.PT1 record 0 is unavailable";
            return false;
        }

        constexpr int width = 640;
        constexpr int height = 400;
        art.sourceSurface.width = width;
        art.sourceSurface.height = height;
        art.sourceSurface.indices.assign(
            static_cast<std::size_t>(width) * height, 0U);
        art.sourceSurface.coverage.assign(
            static_cast<std::size_t>(width) * height, 255U);

        const auto overlay = [&](const char* name) {
            const auto bytes = resources.read(name);
            const auto decoded = ClassicPt1Decoder::decode(bytes, name);
            if (decoded.image.width > static_cast<std::uint32_t>(width) ||
                decoded.image.height > static_cast<std::uint32_t>(height) ||
                decoded.image.pixels.size() != decoded.image.alpha.size()) {
                throw std::runtime_error(std::string("PC-98 title resource outside 640x400: ") + name);
            }
            for (std::uint32_t y = 0; y < decoded.image.height; ++y) {
                for (std::uint32_t x = 0; x < decoded.image.width; ++x) {
                    const auto source = static_cast<std::size_t>(y) *
                                            decoded.image.width + x;
                    if (decoded.image.alpha[source] == 0U) continue;
                    const auto target = static_cast<std::size_t>(y) * width + x;
                    art.sourceSurface.indices[target] = static_cast<std::uint8_t>(
                        decoded.image.pixels[source] & 0x0fU);
                }
            }
        };

        // The PC-98 title plane is split into left/right background parts and
        // a final title/logo overlay. PT1 part coordinates are absolute VRAM
        // coordinates, so no edition-specific placement table is needed here.
        overlay("OPN07L.PT1");
        overlay("OPN07R.PT1");
        overlay("OPN08.PT1");

        art.sourcePalette = palette;
        art.selectorPalette = selectorPalette;
        if (!colorize_indexed_surface(art.sourceSurface, art.sourcePalette,
                                      art.background, error)) {
            art = {};
            return false;
        }
        if (!art.valid()) {
            error = "PC-98 title art did not produce a 640x400 frame";
            art = {};
            return false;
        }
        return true;
    } catch (const std::exception& exception) {
        error = exception.what();
        art = {};
        return false;
    }
}

bool compose_title_screen(const Pc98TitleArt* titleArt,
                          Image& frame, std::string& error) {
    error.clear();
    const Image* background = titleArt != nullptr && titleArt->valid()
                                  ? &titleArt->background : nullptr;
    if (background == nullptr) {
        makeSolid(frame, 0, 0, 0);
        appendError(error, "PC-98 title art unavailable");
        return true;
    }

    // The original PC-98 plane is 640x400. The host framebuffer is 640x480;
    // leave the extra 80 scanlines black. PARAINIT.TXT owns the later source
    // selector and its coordinates.
    makeSolid(frame, 0, 0, 0);
    copyImage(frame, *background, 0, 0);
    return true;
}

bool compose_save_load_modal(const Image& frozenBase,
                             const PM2GameStateView& view,
                             int selected,
                             const Pc98GlyphAtlas* glyphs,
                             Image& frame,
                             std::string& error,
                             const Pc98VisualCatalog* visuals) {
    error.clear();
    if (!frozenBase.valid()) {
        error = "Save/Load modal requested without a frozen base frame";
        return false;
    }
    frame = frozenBase;
    // All WIDDATSL coordinates are source scanlines. Native renderer centres
    // the 400-line PC-98 raster in a 480-line host image.
    const bool letterboxed = frame.width == 640 && frame.height == 480;
    if (letterboxed) {
        constexpr std::size_t rowBytes = 640U * 4U;
        frame.pixels.assign(frozenBase.pixels.begin() + 40U * rowBytes,
                            frozenBase.pixels.begin() + 440U * rowBytes);
        frame.height = 400;
    }
    const auto sourcePalette = resolve_source_palette(
        view.palette, view.palette.selectedTarget);
    if (!sourcePalette.active) {
        error = "PC-98 Save/Load layout has no active source palette";
        return false;
    }
    auto palette = resolve_source_palette(sourcePalette);
    applyPc98PaletteOutputMode(palette, view.pc98DisplayMode);
    const auto& disk = view.disk;
    using Layout = Pc98SaveLoadLayout;
    RetailBackgroundState overlay;
    overlay.active = true;
    overlay.indexedPixels.assign(640U*400U, 0);
    overlay.alpha.assign(640U*400U, 0);
    if (disk.open) {
        drawDiskFrame(overlay, palette, Layout::mainFrameOrigin,
                      Layout::mainFrameWidthBytes, Layout::mainFrameHeightScanlines, visuals);
        drawDiskFrame(overlay, palette, Layout::sideFrameOrigin,
                      Layout::sideFrameWidthBytes, Layout::sideFrameHeight(disk.sideMenuLines), visuals);
        drawMainDiskGrid(overlay, palette);
        drawSideDiskGrid(overlay, palette, disk.sideMenuLines);
        for (std::size_t index = 0; index < disk.headers.size(); ++index) {
            const auto& header = disk.headers[index];
            if (header.empty()) continue;
            auto origin = Layout::headerOrigin;
            if (index == 1U) origin.xBytes += Layout::dateOffsetBytes;
            if (index == 2U) origin.xBytes += Layout::nameOffsetBytes;
            drawDiskText(overlay, glyphs, header, origin, palette, error);
        }

        for (int slotNumber = 1; slotNumber <= Layout::mainRowCount;
             ++slotNumber) {
            const auto& slot = disk.slots[static_cast<std::size_t>(slotNumber - 1)];
            if (!slot.displayed && slot.message.empty()) continue;
            if (slot.displayed) {
                char number[8]{};
                std::snprintf(number, sizeof(number), "%3d", slotNumber);
                drawDiskText(overlay, glyphs, number,
                             Layout::slotTextOrigin(slotNumber,
                                                   Layout::TextField::Number),
                             palette, error);
            }
            if (!slot.message.empty()) {
                drawDiskText(overlay, glyphs, slot.message,
                             Layout::slotTextOrigin(slotNumber,
                                                   Layout::TextField::Date),
                             palette, error);
            } else if (slot.year != 0) {
                drawDiskText(overlay, glyphs, slotDate(slot),
                             Layout::slotTextOrigin(slotNumber,
                                                   Layout::TextField::Date),
                             palette, error);
                drawDiskText(overlay, glyphs, slotName(slot),
                             Layout::slotTextOrigin(slotNumber,
                                                   Layout::TextField::Name),
                             palette, error);
            }
        }

        for(int slot=11;slot<=10+disk.sideMenuLines&&slot<=21;++slot) {
            drawDiskText(overlay,glyphs,disk.sideMessageAt(slot),Layout::sideTextOrigin(slot),palette,error);
        }
        // DTSLC_MAIN exits on left-click without CURSOLE_RESTOR; retain
        // the selected slot beneath TXOPEN/SLCT until the next selection.
        const int diskCursor = view.pendingInput == PendingInputKind::SaveLoad
            ? selected : disk.lastSelection;
        if (diskCursor >= 1 && diskCursor <= Layout::mainRowCount) {
            drawDiskCursor(overlay, palette, Layout::slotCursorOrigin(diskCursor),
                           Layout::mainCursorWidthPixels, Layout::mainCursorHeightScanlines);
        } else if (diskCursor >=11 && diskCursor <=10+disk.sideMenuLines) {
            drawDiskCursor(overlay, palette, Layout::sideCursorOrigin(diskCursor),
                           Layout::cancelCursorWidthPixels, Layout::cancelCursorHeightScanlines);
        }
    }

    // Source TXOPEN(5) is visible during confirmation AND acknowledgement
    // messages (empty slot, disk error, save completed). Never reconstruct
    // its already advanced cursor position as the start of the string.
    const auto& confirmation = view.text.wids[5];
    if (disk.open && confirmation.open && confirmation.sourceRasterized) {
        copyLiveRect(overlay, view.background, confirmation.x, confirmation.y,
                     confirmation.width, confirmation.height);
    }
    if (disk.open && view.pendingInput == PendingInputKind::Dialog &&
        !view.pendingOptions.empty() && view.sourceSelectorOrigin &&
        view.sourceSelectorOrigin->domain == Pc98CoordinateDomain::Selector) {
        const auto selector = *view.sourceSelectorOrigin;
        int longest = Pc98SelectorLayout::minimumOptionWidthBytes;
        for (const auto& option : view.pendingOptions)
            longest = std::max(longest, static_cast<int>(option.size()));
        const int width = longest + 2;
        const int height = static_cast<int>(view.pendingOptions.size()) *
            Pc98SelectorLayout::rowStepScanlines +
            Pc98SelectorLayout::windowBottomMarginScanlines + 16;
        if (view.sourceSelectorTextRasterized &&
            copyLiveRect(overlay, view.background, selector.x, selector.y, width, height)) {
            // WIDSLCT::WINDOW_SELECT_ON reduces the inclusive X2/Y2 by 1/2.
            if (!view.sourceSelectorFocusLive && selected >= 0 && selected < static_cast<int>(view.pendingOptions.size())) {
                const auto row = Pc98SelectorLayout::optionOrigin(selector, selected);
                Pc98VideoWid::invertSelectorRow(overlay,
                    Pc98ByteRect{Pc98ByteX{static_cast<unsigned>(row.xBytes)},
                        static_cast<unsigned>(row.yScanline),
                        static_cast<unsigned>(longest), 19U});
            }
        } else {
            appendError(error, "DSKTOOL live selector raster unavailable");
        }
    }
    // Colorize the indexed layer once, preserving every uncovered underlay
    // pixel even when LCD mode maps multiple indices to the same RGB value.
    for (int y = 0; y < 400; ++y) for (int x = 0; x < 640; ++x) {
        const auto at = static_cast<std::size_t>(y)*640+x;
        if (!overlay.alpha[at]) continue;
        const auto color = resolve_source_color(palette, overlay.indexedPixels[at]);
        pixel(frame,x,y,color.r,color.g,color.b);
    }
    if (letterboxed) {
        Image source = std::move(frame);
        frame = frozenBase;
        copyImage(frame, source, 0, 40);
    }
    return true;
}

} // namespace pm2
