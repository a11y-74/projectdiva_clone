#pragma once
#include "PortableRenderSession.h"
#include <algorithm>

namespace Comfy::PortableDsc {
    // Use dense display rows while retaining the original ROM IDs in settings.
    struct MobileCustomization {
        std::vector<int> ids;
        using Names = std::vector<std::string>;
        Names banks[3];
        int previewCategory=0, previewId=-1;
        bool previewChanged=false;

        void Preview(const RenderFrontendData& f) {
            previewCategory=f.soundCategory;
            previewId=previewCategory && f.soundCursor>=0 && f.soundCursor<int(ids.size()) ? ids[f.soundCursor] : -1;
            previewChanged=true;
        }
        static int& Index(PauseSettings& s,int category) {
            return category==1?s.hitSoundIndex:category==2?s.slideSoundIndex:s.chainSlideSoundIndex;
        }
        void Labels(RenderFrontendData& f) const {
            std::string* labels[]={&f.hitSoundLabel,&f.slideSoundLabel,&f.chainSlideSoundLabel};
            for(int i=0;i<3;i++) {
                int id=Index(f.settings,i+1);
                *labels[i]=id>=0 && id<int(banks[i].size())?banks[i][id]:"";
            }
        }
        void Open(RenderFrontendData& f,int category) {
            f.customPage=1;
            f.soundCategory=category;
            f.customCursor=category-1;
            f.soundCursor=0;
            f.soundChoices.clear();
            ids.clear();
            const auto& names=banks[category-1];
            for(int i=0;i<int(names.size());i++) if(!names[i].empty()) {
                if(i==Index(f.settings,category)) f.soundCursor=int(ids.size());
                ids.push_back(i);
                f.soundChoices.push_back(names[i]);
            }
            Preview(f);
        }
        // Return false when Back should leave customization entirely.
        bool Action(RenderFrontendData& f,int action) {
            auto& s=f.settings;
            int& cur=f.customCursor;
            int dir=action==0 || action==2 ? -1 : 1;
            if(action==5) {
                if(!f.customPage) return false;
                cur=f.customPage-1;
                f.soundCategory=f.customPage=0;
                Preview(f);
            } else if(f.soundCategory) {
                if(action==6 || action==7) Open(f,1+(f.soundCategory+(action==6?1:0))%3);
                else if(!ids.empty()) {
                    if(action==4) Index(s,f.soundCategory)=ids[f.soundCursor];
                    else if(action>=0 && action<4)
                        f.soundCursor=std::clamp(f.soundCursor+dir*(action<2?1:7),0,int(ids.size())-1);
                    Preview(f);
                }
            } else if(action==0 || action==1) {
                int count=f.customPage?14:2;
                cur=(cur+count+dir)%count;
            } else if(action>=2 && action<=4) {
                if(!f.customPage) {
                    if(cur==0) Open(f,1);
                    else { f.customPage=2; cur=0; }
                } else if(cur==0) s.noteIconStyle=NoteIconStyle((int(s.noteIconStyle)+dir+4)%4);
                else if(cur==1) s.tapPadOpacity=std::clamp(s.tapPadOpacity+dir*10,0,100);
                else {
                    TriggerBind* slots[]={&s.bindL1,&s.bindR1,&s.bindL2,&s.bindR2};
                    auto& bind=cur<6?*slots[cur-2]:s.padButtons[cur-6];
                    int count=int(TriggerBind::Count);
                    bind=TriggerBind((int(bind)+dir+count)%count);
                }
            }
            Labels(f);
            return true;
        }
        int Tap(RenderFrontendData& f,FrontendHit hit) {
            if(hit.index>=1000) return 4;
            if(hit.index>=30) { Open(f,hit.index-29); return -1; }
            if(hit.index==19) { f.customCursor=f.customCursor<6?6:0; return -1; }
            if(hit.index==21) return 2;
            if(hit.index==22) return 3;
            if(hit.index==23) return 4;
            if(hit.index==24) { Preview(f); return -1; }
            f.customCursor=hit.index;
            return hit.direction<0?2:3;
        }
    };
}
