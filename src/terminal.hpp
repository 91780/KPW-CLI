#pragma once
#include <algorithm>
#include <regex>
#include <sstream>
#include <string>
#include <utility>
#include <vector>

struct CardPicker {
    enum Key { up=256, down, left, right, escape };
    enum class Stage { Lobby, Draw, Play, Cleanup, Other };
    enum class Target { None, OpponentHero, CopyCard, StealCost, StealCard };
    using Entry=std::pair<std::string,std::string>;
    std::vector<Entry> rows[3];
    std::vector<Entry> selected; // (card ID, optional hero slot)
    std::size_t cursor=0;
    int tab=0;
    bool opened=false, lobby=false;
    Stage stage=Stage::Other;
    bool drawDone=false, cleanupDone=false, myTurn=false, opponentHasHiddenHand=false;
    Target target=Target::None;
    std::vector<Entry> targetRows, opponentOriginalHeroes, opponentVisibleHand;
    std::size_t targetCursor=0;
    std::string targetCard, stealCost;
    std::string assigning, notice, pending, basis, primaryHero, secondaryHero;
    std::vector<std::string> previewLines;
    std::size_t previewOffset=0;

    static std::string base(const std::string& view) {
        auto i=view.find("卡牌王 1.2 CLI");
        if(i==std::string::npos)i=view.find("卡牌王 CLI");
        return i==std::string::npos?view:view.substr(i);
    }
    void reset() {
        lobby=false;stage=Stage::Other;drawDone=false;cleanupDone=false;myTurn=false;opponentHasHiddenHand=false;
        opponentOriginalHeroes.clear();opponentVisibleHand.clear();
        for(auto& row:rows)row.clear();
        cancel();cursor=0;tab=0;basis.clear();
    }
    void clearTarget() {
        target=Target::None;targetRows.clear();targetCursor=0;targetCard.clear();stealCost.clear();
    }
    void cancel() {
        clearTarget();
        clearPreview();
        opened=false;primaryHero.clear();secondaryHero.clear();selected.clear();assigning.clear();notice.clear();
    }
    void clearPreview(){
        pending.clear();previewLines.clear();previewOffset=0;
    }
    void escapePicker() {
        if(!pending.empty()){clearPreview();opened=true;}
        else if(target!=Target::None)clearTarget();
        else cancel();
    }
    bool sync(const std::string& text) {
        std::string state=base(text);
        if(state==basis)return false;
        reset();basis=std::move(state);
        static const std::regex cards(R"(#([0-9]+) (.+?)；)");
        static const std::regex heroes(R"(\[([0-9]+)\]([^ \r\n]+))");
        std::istringstream read(basis);
        int heroLine=0, statusLine=0;
        for(std::string l;std::getline(read,l);){
            int zone=l.rfind("你的手牌",0)==0?0:l.rfind("你的保护位",0)==0?1:-1;
            if(zone>=0) {
                for(std::sregex_iterator it(l.begin(),l.end(),cards),end;it!=end;++it)
                    rows[zone].emplace_back((*it)[1],(*it)[2]);
            } else if(l.rfind("对手手牌",0)==0) {
                // This printed row contains only revealed cards and a count of face-down cards.
                for(std::sregex_iterator it(l.begin(),l.end(),cards),end;it!=end;++it)
                    opponentVisibleHand.emplace_back((*it)[1],(*it)[2]);
                opponentHasHiddenHand=l.find("张背面朝上")!=std::string::npos;
            } else if(heroLine<2&&l.rfind("  英雄：",0)==0) {
                for(std::sregex_iterator it(l.begin(),l.end(),heroes),end;it!=end;++it){
                    const std::string name=(*it)[2];
                    if(name.find("已离场")!=std::string::npos)continue;
                    if(heroLine==0)rows[2].emplace_back((*it)[1],name);
                    else if(name.find("临时")==std::string::npos){
                        const std::string slot=(*it)[1];
                        opponentOriginalHeroes.emplace_back(slot,slot+" "+name);
                    }
                }
                ++heroLine;
            } else if(statusLine<2&&(l.rfind("  A：HP ",0)==0||l.rfind("  B：HP ",0)==0)){
                if(statusLine++==0)myTurn=l.find("← 当前出牌")!=std::string::npos;
            } else if(l.rfind("开局：",0)==0){
                stage=Stage::Lobby;
            } else if(l.rfind("摸牌：",0)==0){
                stage=Stage::Draw;
                drawDone=l.find("你已确认。")!=std::string::npos;
            } else if(l.rfind("轮到 ",0)==0&&l.find(" 出牌。")!=std::string::npos){
                stage=Stage::Play;
            } else if(l.rfind("轮末整理。",0)==0){
                stage=Stage::Cleanup;
            } else if(l=="你已完成整理，正在等待对手。"){
                cleanupDone=true;
            }
        }
        lobby=stage==Stage::Lobby;
        if(lobby) rows[2]={{"warrior","战士"},{"priest","牧师"},{"wizard","巫师"},{"scientist","科学家"}};
        cursor=0;tab=lobby?2:0;
        return true;
    }
    void arrow(int ch) {
        if(target!=Target::None){
            if(ch==up||ch==left)targetCursor=(targetCursor+targetRows.size()-1)%targetRows.size();
            if(ch==down||ch==right)targetCursor=(targetCursor+1)%targetRows.size();
            return;
        }
        if(!opened){opened=true;cursor=0;tab=lobby?2:0;if(ch==up||ch==down)return;}
        if(lobby&&(ch==left||ch==right))return;
        if(ch==left||ch==right){tab=(tab+(ch==left?2:1))%3;cursor=0;}
        else if(!rows[tab].empty())cursor=(cursor+rows[tab].size()+(ch==up?-1:1))%rows[tab].size();
    }
    void pick() {
        if(target!=Target::None)return;
        if(rows[tab].empty())return;
        const auto& row=rows[tab][cursor];
        const auto& id=row.first;
        const auto& name=row.second;
        notice.clear();
        if(lobby){
            if(id=="warrior"||id=="priest")primaryHero=id;
            else secondaryHero=id;
            return;
        }
        if(tab==2) {
            if(assigning.empty()){notice="先从手牌或保护牌选择技能牌，再指定英雄。";return;}
            selected.emplace_back(assigning,id);assigning.clear();tab=0;cursor=0;return;
        }
        const auto it=std::find_if(selected.begin(),selected.end(),[&](const auto& x){return x.first==id;});
        if(it!=selected.end()){selected.erase(it);return;}
        if(stage==Stage::Play&&myTurn&&name.find("技能牌")!=std::string::npos){assigning=id;tab=2;cursor=0;return;}
        selected.emplace_back(id,"");
    }
    std::string cardName(const std::string& id) const {
        for(int zone=0;zone<2;++zone)for(const auto& row:rows[zone])if(row.first==id)return row.second;
        return {};
    }
    std::string skillLabel(const std::string& id,const std::string& hero) const {
        for(const auto& row:rows[2])if(row.first==hero){
            const auto& name=row.second;
            const auto card=cardName(id);
            const auto rank=!card.empty()&&card.front()>='1'&&card.front()<='3'?static_cast<std::size_t>(card.front()-'1'):3;
            std::string effect;
            if(rank<3){
                static const char* warrior[]={"升级同批攻击牌","公开对手手牌","同批可打出至多三张名称不同的攻击牌"};
                static const char* priest[]={"升级同批防守牌","回复35点HP","抵御本回合承受的攻击并额外回复HP"};
                static const char* wizard[]={"按记录的伤害回复HP","取双方HP的平均值并按规则取整","使对手弃最多三张手牌"};
                static const char* scientist[]={"让对手猜本次提交的新牌","反转并重算对手上一回合的第二批出牌","限制对手下一次符合条件的技能"};
                if(name.rfind("战士",0)==0)effect=warrior[rank];
                else if(name.rfind("牧师",0)==0)effect=priest[rank];
                else if(name.rfind("巫师",0)==0)effect=wizard[rank];
                else if(name.rfind("科学家",0)==0)effect=scientist[rank];
            }
            return " → "+name+(effect.empty()?"":"（"+effect+"）");
        }
        return {};
    }
    bool choosing(Target next,std::vector<Entry> choices,const std::string& emptyHint) {
        if(choices.empty()){notice=emptyHint;return false;}
        target=next;targetCursor=0;targetRows=std::move(choices);notice.clear();return true;
    }
    std::vector<Entry> ownChoices(const std::string& id,bool copying) const {
        std::vector<Entry> result;
        for(int zone=0;zone<2;++zone)for(const auto& row:rows[zone]){
            if(row.first==id)continue;
            if(copying&&(row.second=="分身"||row.second=="灵珠"||row.second=="魔丸"))continue;
            result.emplace_back(row.first,(zone==0?"手牌 #":"保护位 #")+row.first+" "+row.second);
        }
        return result;
    }
    std::vector<Entry> stealChoices() const {
        std::vector<Entry> result;
        if(opponentHasHiddenHand)result.emplace_back("blind","随机拿一张背面朝上的对手手牌");
        for(const auto& row:opponentVisibleHand)result.emplace_back(row.first,"对手已公开的手牌 #"+row.first+" "+row.second);
        return result;
    }
    std::string standalone() {
        if(lobby)return command();
        if(target!=Target::None)return {};
        if(stage!=Stage::Draw&&(stage!=Stage::Play||!myTurn)){
            notice="现在不能独立出牌，请按牌桌上的提示操作。";return {};
        }
        if(stage==Stage::Draw&&drawDone){notice="你已完成摸牌，正在等对手。";return {};}
        if(!assigning.empty()){notice="请先指定技能使用的英雄。";return {};}
        if(selected.empty()){pick();if(selected.empty())return {};}
        if(selected.size()!=1){notice="独立出牌每次只选一张。";return {};}
        const auto [id,hero]=selected.front();
        const auto name=cardName(id);
        if(stage==Stage::Draw&&name!="偷子"&&name!="灵珠"){
            notice="摸牌阶段可使用偷子。如果上一轮受到魔丸影响，也可以按规则使用灵珠。";return {};
        }
        if(name=="变身茄子"){
            if(choosing(Target::OpponentHero,opponentOriginalHeroes,"对手没有尚未离场的原始英雄，不能使用变身茄子。"))targetCard=id;
            return {};
        }
        if(name=="分身"){
            if(choosing(Target::CopyCard,ownChoices(id,true),"没有可模仿的牌。分身不能模仿灵珠、魔丸或其他尚未变化的分身。"))targetCard=id;
            return {};
        }
        if(name=="顺手牵羊"){
            if(stealChoices().empty()){notice="对手没有手牌，不能使用顺手牵羊。";return {};}
            if(choosing(Target::StealCost,ownChoices(id,false),"你没有另一张牌可以支付顺手牵羊的费用。"))targetCard=id;
            return {};
        }
        return hero.empty()?"use "+id:"skill "+id+" "+hero;
    }
    std::string chooseTarget() {
        const std::string value=targetRows[targetCursor].first;
        if(target==Target::StealCost){
            if(choosing(Target::StealCard,stealChoices(),"对手没有可选手牌。"))stealCost=value;
            return {};
        }
        std::string result="use "+targetCard+" ";
        if(target==Target::StealCard)result+=stealCost+" ";
        result+=value;
        clearTarget();return result;
    }
    bool admitsDoneKey() const {
        return stage==Stage::Draw||stage==Stage::Cleanup;
    }
    std::string finishPhase() {
        if(!admitsDoneKey())return {};
        if(stage==Stage::Draw&&drawDone){notice="你已完成摸牌，正在等对手。";return {};}
        if(stage==Stage::Cleanup&&cleanupDone){notice="你已完成整理，正在等待对手。";return {};}
        return "done";
    }
    std::string command() {
        if(target!=Target::None)return chooseTarget();
        if(lobby){
            if(primaryHero.empty()||secondaryHero.empty()){notice="请从战士、牧师中选一位，从巫师、科学家中选一位。";return {};}
            auto result="heroes "+primaryHero+" "+secondaryHero;
            cancel();
            return result;
        }
        if(stage==Stage::Draw){
            notice=drawDone?"你已完成摸牌，正在等对手。":"回车不会打出选中的牌。按 Ctrl+G 或输入 done 完成摸牌。";
            return {};
        }
        if(stage==Stage::Cleanup){
            notice=cleanupDone?"你已完成整理，正在等待对手。":"回车不会打出选中的牌。按 Ctrl+G 或输入 done 完成整理。";
            return {};
        }
        if(stage!=Stage::Play||!myTurn){notice="现在不能预览出牌，请按牌桌上的提示操作。";return {};}
        if(!assigning.empty()){notice="请先用空格指定技能牌的英雄。";return {};}
        if(selected.empty()){pick();if(selected.empty())return {};}
        auto result=std::string("preview");
        for(const auto& [id,hero]:selected)result+=" "+id+(hero.empty()?"":":"+hero);
        opened=false;return result;
    }
    std::string overlay(std::size_t cardLimit=static_cast<std::size_t>(-1)) const {
        if(!pending.empty())return "\n回车确认同一动作；Esc 取消。\n";
        if(target!=Target::None){
            std::ostringstream out;
            if(target==Target::OpponentHero)out<<"\n变身茄子：请选择要模仿的对手原始英雄。\n";
            if(target==Target::CopyCard)out<<"\n分身：请选择要模仿的另一张牌。\n";
            if(target==Target::StealCost)out<<"\n顺手牵羊：先从自己的手牌或保护位选一张牌作为费用。\n";
            if(target==Target::StealCard)out<<"\n顺手牵羊：已选费用 #"<<stealCost<<"。请选择要拿的对手手牌。\n";
            out<<"↑↓选择，回车"<<(target==Target::StealCost?"继续":"确认使用")<<"，Esc 取消并返回选牌。\n";
            for(std::size_t i=0;i<targetRows.size();++i)
                out<<(i==targetCursor?" > ":"   ")<<targetRows[i].second<<"\n";
            return out.str();
        }
        const bool canDraw=stage==Stage::Draw&&!drawDone;
        const bool canClean=stage==Stage::Cleanup&&!cleanupDone;
        if(!opened){
            if(canDraw)return "\n方向键查看自己的牌。按 Ctrl+G 或输入 done 完成摸牌。\n";
            if(canClean)return "\n方向键查看自己的牌。\n";
            return "\n方向键查看牌和英雄；也可以直接输入文字指令。\n";
        }
        static const char* labels[]={"手牌","保护牌","英雄"};
        std::ostringstream out;
        out<<"\n方向键选牌：↑↓移动，←→切栏，空格选择，Esc 返回";
        if(stage==Stage::Play&&myTurn)out<<"，回车预览第二批出牌";
        out<<"。\n";
        if(lobby)out<<"开局：空格分别选两组英雄，回车提交。\n";
        else if(canDraw)out<<"按 U 使用选中的偷子或灵珠。按 Ctrl+G 或输入 done 完成摸牌。\n";
        else if(stage==Stage::Draw)out<<"你已完成摸牌，正在等对手。\n";
        else if(stage==Stage::Play&&myTurn)out<<"按 U 单独使用选中的牌。有些英雄技能仍需用文字指令指定目标。\n";
        for(int i=0;i<3;i++)out<<(i==tab?" [":"  ")<<labels[i]<<(i==tab?"]":" ");
        out<<"\n";
        const auto size=rows[tab].size();
        const auto count=std::min(cardLimit,size);
        const auto first=count>0&&size>count?std::min(size-count,cursor>count/2?cursor-count/2:std::size_t{0}):0;
        for(std::size_t i=first;i<first+count;++i) {
            const auto& row=rows[tab][i];
            const auto& id=row.first;
            const auto& name=row.second;
            const auto picked=std::find_if(selected.begin(),selected.end(),[&](const auto& x){return x.first==id;});
            const bool chosen=(lobby&&(id==primaryHero||id==secondaryHero))||picked!=selected.end();
            out<<(i==cursor?" > ":"   ")<<((lobby||tab!=2)&&chosen?"[√] ":"")<<id<<" "<<name;
            if(tab!=2&&picked!=selected.end()&&!picked->second.empty())out<<skillLabel(id,picked->second);
            out<<"\n";
        }
        if(size>count)out<<"↑↓ 查看其余牌：" <<(first+1)<<"–"<<(first+count)<<" / "<<size<<"\n";
        if(rows[tab].empty())out<<"  无可选项。\n";
        if(!assigning.empty())out<<"为技能牌 #"<<assigning<<" 选择英雄，再按空格。\n";
        if(!notice.empty())out<<notice<<"\n";
        return out.str();
    }
    std::string accept(std::string command) {
        if(command.empty()&&!pending.empty()){command=pending;clearPreview();}
        else if(!command.empty()){clearPreview();}
        return command;
    }
    static std::vector<std::string> wrapped(const std::string& line,std::size_t width){
        std::vector<std::string> result(1);
        std::size_t cells=0;
        for(std::size_t pos=0;pos<line.size();){
            const auto byte=static_cast<unsigned char>(line[pos]);
            const auto n=std::min<std::size_t>(line.size()-pos,byte<0x80?1:byte<0xe0?2:byte<0xf0?3:4);
            unsigned cp=byte& (n==1?0x7f:n==2?0x1f:n==3?0x0f:0x07);
            for(std::size_t i=1;i<n;++i)cp=(cp<<6)|(static_cast<unsigned char>(line[pos+i])&0x3f);
            const std::size_t step=(cp>=0x2e80&&cp<=0xa4cf)||(cp>=0xac00&&cp<=0xd7af)||(cp>=0xff00&&cp<=0xff60)||cp>=0x20000?2:1;
            if(cells&&cells+step>width){result.emplace_back();cells=0;}
            result.back().append(line,pos,n);cells+=step;pos+=n;
        }
        return result;
    }
    static std::string logExcerpt(const std::string& shown){
        const auto start=shown.find("公开战报（");
        const auto end=shown.find("卡牌王 1.2 CLI");
        if(start==std::string::npos||end==std::string::npos||start>=end)return {};
        return shown.substr(start,end-start);
    }
    bool canCompact() const {
        return stage==Stage::Play||stage==Stage::Draw||stage==Stage::Cleanup;
    }
    std::string compactTable(const std::string& shown,int columns,int height) const {
        const auto width=static_cast<std::size_t>(std::max(14,columns-1));
        const auto room=static_cast<std::size_t>(std::max(8,height-1)); // reserve a row for input
        std::vector<std::string> core, zones, recent, overlayLines;
        auto append=[&](std::vector<std::string>& rows,const std::string& line){
            for(auto& piece:wrapped(line,width))rows.push_back(std::move(piece));
        };
        auto prefix=[](const std::string& line,const char* key){return line.rfind(key,0)==0;};
        std::istringstream table(shown);
        bool inHistory=false, magicCapacityCheck=false;
        for(std::string line;std::getline(table,line);){
            if(line=="最近结算："){inHistory=true;continue;}
            if(inHistory){if(!line.empty())recent.push_back(line);continue;}
            if(prefix(line,"魔丸结束后的容量检查"))magicCapacityCheck=true;
            if(prefix(line,"卡牌王 1.2 CLI")||prefix(line,"  A：HP ")||prefix(line,"  B：HP ")||
               prefix(line,"未执行：")||prefix(line,"摸牌：")||prefix(line,"轮到 ")||
               prefix(line,"本回合已实际出牌：")||prefix(line,"还未实际出牌")||
               prefix(line,"8848 待结算")||prefix(line,"轮末整理。")||
               prefix(line,"按 Ctrl+G 或输入 done 完成整理。")||prefix(line,"你已完成整理")||
               prefix(line,"魔丸结束后的容量检查")||prefix(line,"已登记献祭")){
                append(core,line);
            }else if(prefix(line,"对手手牌")||prefix(line,"对手保护位")||
                    (!opened&&(prefix(line,"你的手牌")||prefix(line,"你的保护位")))){
                append(zones,line);
            }
        }
        if(stage==Stage::Draw)append(core,"保护位可用 drawmove 或 drawexchange 调整。");
        if(stage==Stage::Cleanup&&!cleanupDone&&!magicCapacityCheck)append(core,"可用 move 或 exchange 调整保护位。");
        const auto rowLimit=std::min<std::size_t>(8,core.size()+7<room?room-core.size()-7:1);
        std::istringstream controls(overlay(rowLimit));
        for(std::string line;std::getline(controls,line);)if(!line.empty())append(overlayLines,line);
        std::ostringstream out;
        std::size_t used=0;
        auto print=[&](const std::string& line){if(used<room){out<<line<<"\n";++used;}};
        for(const auto& line:core)print(line);
        for(const auto& line:zones)
            if(used+overlayLines.size()+5<room||(!opened&&used+overlayLines.size()+1<room))print(line);
        for(const auto& line:overlayLines)print(line);
        const auto title=wrapped("最近结算（完整战报：log）：",width);
        std::vector<std::vector<std::string>> tail;
        if(used+title.size()<=room){
            auto budget=room-used-title.size();
            for(auto it=recent.rbegin();it!=recent.rend()&&tail.size()<4;++it){
                auto entry=wrapped(*it,width);
                if(entry.size()>budget)break;
                budget-=entry.size();tail.push_back(std::move(entry));
            }
            for(const auto& line:title)print(line);
            for(auto it=tail.rbegin();it!=tail.rend();++it)for(const auto& line:*it)print(line);
        }
        return out.str();
    }
    std::string previewScreen(int columns,int height,int scroll=0){
        const std::size_t width=static_cast<std::size_t>(std::max(14,columns-1));
        std::vector<std::string> header,details;
        for(std::size_t i=0;i<previewLines.size();++i){
            auto& dest=i<3?header:details;
            for(auto& line:wrapped(previewLines[i],width))dest.push_back(std::move(line));
        }
        auto foot=wrapped("回车确认同一动作；Esc 返回选牌。",width);
        const int fixed=static_cast<int>(header.size()+foot.size());
        const auto maxVisible=static_cast<std::size_t>(std::max(1,height-fixed-4));
        const auto maxOffset=details.size()>maxVisible?details.size()-maxVisible:0;
        if(scroll>0&&previewOffset<maxOffset)++previewOffset;
        if(scroll<0&&previewOffset>0)--previewOffset;
        previewOffset=std::min(previewOffset,maxOffset);
        std::ostringstream out;
        for(const auto& line:header)out<<line<<"\n";
        out<<"\n";
        const auto end=std::min(details.size(),previewOffset+maxVisible);
        for(std::size_t j=previewOffset;j<end;++j)out<<details[j]<<"\n";
        if(maxOffset)out<<"↑↓ 查看明细 "<<(previewOffset+1)<<"–"<<end<<" / "<<details.size()<<"\n";
        for(const auto& line:foot)out<<line<<"\n";
        return out.str();
    }
    void observe(const std::string& command,const std::string& view) {
        sync(view);
        if(command.rfind("preview ",0)==0&&view.find("未执行：")==std::string::npos){
            const auto first=view.find("预览（尚未出牌）");
            const auto last=view.find("卡牌王 1.2 CLI",first);
            if(first==std::string::npos||last==std::string::npos)return;
            std::istringstream lines(view.substr(first,last-first));
            clearPreview();
            for(std::string l;std::getline(lines,l);)previewLines.push_back(std::move(l));
            while(!previewLines.empty()&&previewLines.back().empty())previewLines.pop_back();
            pending="final "+command.substr(8);
        }
    }
};
