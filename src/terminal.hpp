#pragma once
#include <algorithm>
#include <regex>
#include <sstream>
#include <string>
#include <utility>
#include <vector>

struct CardPicker {
    enum Key { up=256, down, left, right, escape };
    using Entry=std::pair<std::string,std::string>;
    std::vector<Entry> rows[3];
    std::vector<Entry> selected; // (card ID, optional hero slot)
    std::size_t cursor=0;
    int tab=0;
    bool opened=false, lobby=false;
    std::string assigning, notice, pending, basis, primaryHero, secondaryHero;

    static std::string base(const std::string& view) {
        auto i=view.find("卡牌王 1.2 CLI");
        if(i==std::string::npos)i=view.find("卡牌王 CLI");
        return i==std::string::npos?view:view.substr(i);
    }
    void reset() {
        lobby=false;primaryHero.clear();secondaryHero.clear();
        for(auto& row:rows)row.clear();
        selected.clear();cursor=0;tab=0;opened=false;assigning.clear();notice.clear();pending.clear();basis.clear();
    }
    void cancel() {
        opened=false;primaryHero.clear();secondaryHero.clear();selected.clear();assigning.clear();notice.clear();pending.clear();
    }
    bool sync(const std::string& text) {
        std::string state=base(text);
        if(state==basis)return false;
        cancel();basis=std::move(state);
        for(auto& r:rows)r.clear();
        static const std::regex cards(R"(#([0-9]+) (.+?)；)");
        static const std::regex heroes(R"(\[([0-9]+)\]([^ \r\n]+))");
        std::istringstream read(basis);
        bool readHeroes=false;
        for(std::string l;std::getline(read,l);){
            int zone=l.rfind("你的手牌",0)==0?0:l.rfind("你的保护位",0)==0?1:-1;
            if(zone>=0) {
                for(std::sregex_iterator it(l.begin(),l.end(),cards),end;it!=end;++it)
                    rows[zone].emplace_back((*it)[1],(*it)[2]);
            } else if(!readHeroes&&l.rfind("  英雄：",0)==0) {
                readHeroes=true;
                for(std::sregex_iterator it(l.begin(),l.end(),heroes),end;it!=end;++it)
                    if((*it)[2].str().find("已离场")==std::string::npos)rows[2].emplace_back((*it)[1],(*it)[2]);
            }
        }
        lobby=basis.find("开局：")!=std::string::npos;
        if(lobby) rows[2]={{"warrior","战士"},{"priest","牧师"},{"wizard","巫师"},{"scientist","科学家"}};
        cursor=0;tab=lobby?2:0;
        return true;
    }
    void arrow(int ch) {
        if(!opened){opened=true;cursor=0;tab=lobby?2:0;if(ch==up||ch==down)return;}
        if(lobby&&(ch==left||ch==right))return;
        if(ch==left||ch==right){tab=(tab+(ch==left?2:1))%3;cursor=0;}
        else if(!rows[tab].empty())cursor=(cursor+rows[tab].size()+(ch==up?-1:1))%rows[tab].size();
    }
    void pick() {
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
        if(name.find("技能牌")!=std::string::npos){assigning=id;tab=2;cursor=0;return;}
        selected.emplace_back(id,"");
    }
    std::string standalone() {
        if(lobby)return command();
        if(!assigning.empty()){notice="请先指定技能使用的英雄。";return {};}
        if(selected.empty()){pick();if(selected.empty())return {};}
        if(selected.size()!=1){notice="独立出牌每次只选一张。";return {};}
        const auto [id,hero]=selected.front();
        auto result=hero.empty()?"use "+id:"skill "+id+" "+hero;
        cancel();
        return result;
    }
    std::string command() {
        if(lobby){
            if(primaryHero.empty()||secondaryHero.empty()){notice="请从战士、牧师中选一位，从巫师、科学家中选一位。";return {};}
            auto result="heroes "+primaryHero+" "+secondaryHero;
            cancel();
            return result;
        }
        if(!assigning.empty()){notice="请先用空格指定技能牌的英雄。";return {};}
        if(selected.empty()){pick();if(selected.empty())return {};}
        auto result=std::string("preview");
        for(const auto& [id,hero]:selected)result+=" "+id+(hero.empty()?"":":"+hero);
        opened=false;return result;
    }
    std::string overlay() const {
        if(!pending.empty())return "\n回车确认同一动作；Esc 取消。\n";
        if(!opened)return "\n方向键选牌；也可以直接输入文字指令。\n";
        static const char* labels[]={"手牌","保护牌","英雄"};
        std::ostringstream out;
        out<<"\n方向键选牌：↑↓移动，←→切栏，空格选择，回车预览，Esc 返回。\n";
        if(lobby)out<<"开局：空格分别选两组英雄，回车提交。\n";
        else out<<"U 独立出牌（需要目标或费用的牌仍可用文字指令）。\n";
        for(int i=0;i<3;i++)out<<(i==tab?" [":"  ")<<labels[i]<<(i==tab?"]":" ");
        out<<"\n";
        for(std::size_t i=0;i<rows[tab].size();++i) {
            const auto& row=rows[tab][i];
            const auto& id=row.first;
            const auto& name=row.second;
            bool chosen=(lobby&&(id==primaryHero||id==secondaryHero))||std::any_of(selected.begin(),selected.end(),[&](const auto& x){return x.first==id;});
            out<<(i==cursor?" > ":"   ")<<((lobby||tab!=2)&&chosen?"[√] ":"")<<id<<" "<<name<<"\n";
        }
        if(rows[tab].empty())out<<"  无可选项。\n";
        if(!assigning.empty())out<<"为技能牌 #"<<assigning<<" 选择英雄，再按空格。\n";
        if(!notice.empty())out<<notice<<"\n";
        return out.str();
    }
    std::string accept(std::string command) {
        if(command.empty()&&!pending.empty()){command=std::move(pending);pending.clear();}
        else if(!command.empty()){pending.clear();}
        return command;
    }
    void observe(const std::string& command,const std::string& view) {
        sync(view);
        if(command.rfind("preview ",0)==0&&view.find("未执行：")==std::string::npos){
            pending="final "+command.substr(8);
        }
    }
};
