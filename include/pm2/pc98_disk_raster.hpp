#pragma once
#include "pm2/pc98_script_session.hpp"
#include "pm2/framebuffer.hpp"
namespace pm2 {
struct PM2GameStateView;
void drawDiskSourceCommand(RetailBackgroundState&,const RetailDiskState&,int,int,const Pc98GlyphAtlas*,const Pc98VisualCatalog*);
bool renderLiveDiskPage(const PM2GameStateView&,int,Image&,std::string&);
}
