#include "game.hpp"
#include <algorithm>
#include <array>
#include <charconv>
#include <sstream>
#include <stdexcept>
#include <set>
#include <utility>
namespace kpw {
namespace {
bool lifecycle_contains(const std::vector<int>& v,int id) {
    return std::find(v.begin(),v.end(),id)!=v.end();
}
void lifecycle_erase(std::vector<int>& v,int id) {
    const auto it=std::find(v.begin(),v.end(),id);
    if(it!=v.end()) v.erase(it);
}
std::vector<std::string> lifecycle_tokens(std::string_view args) {
    std::istringstream input{std::string(args)};
    std::vector<std::string> words;
    for(std::string word;input>>word;) words.push_back(std::move(word));
    return words;
}
}
Game::Game(std::uint32_t seed):rng(seed) {
    p[0].name="A"; p[1].name="B"; cards.push_back({});
    for(int k=0;k<=static_cast<int>(Kind::Skill3);++k) for(int j=0;j<info(static_cast<Kind>(k)).copies;++j){
        deck.push_back(static_cast<int>(cards.size()));
        cards.push_back({static_cast<Kind>(k),static_cast<Kind>(k),false,0});
    }
    std::shuffle(deck.begin(),deck.end(),rng);
}
void Game::say(std::string t){
    events.push_back(std::move(t));
}
bool Game::inHand(int i,int id) const { return i>=0&&i<2&&lifecycle_contains(p[i].hand,id); }
bool Game::owns(int i,int id) const {
    return id>0 && static_cast<std::size_t>(id)<cards.size() && i>=0&&i<2 &&
           (inHand(i,id)||lifecycle_contains(p[i].protection,id));
}
void Game::removeOwned(int i,int id) {
    if(!owns(i,id)) throw std::runtime_error("你没有这张牌。");
    lifecycle_erase(p[i].hand,id); lifecycle_erase(p[i].protection,id);
}
void Game::throwAway(int id) {
    auto& c=cards.at(static_cast<std::size_t>(id)); c.kind=c.original; c.revealed=false; c.freshRound=0; c.discardDrawChain=false;
    discard.push_back(id);
}
void Game::useUp(int i,int id){ removeOwned(i,id); throwAway(id); }
int Game::protectLimit(int i) const {
    return 2+static_cast<int>(std::count_if(p[i].pearlUntil.begin(),p[i].pearlUntil.end(),[&](int n){return n>=round;}));
}
int Game::nextProtectLimit(int i) const {
    return 2+static_cast<int>(std::count_if(p[i].pearlUntil.begin(),p[i].pearlUntil.end(),[&](int n){return n>round;}));
}
int Game::availableHero(int i,std::string_view s) const {
    if(!s.empty()&&((s.front()>='0'&&s.front()<='9')||s.front()=='#')){
        int n=readInt(s.front()=='#'?s.substr(1):s,1,static_cast<int>(p[i].heroes.size()));
        if(!p[i].heroes[n-1].alive) throw std::runtime_error("该英雄已不可用。");
        return n;
    }
    const Hero k=readHero(s); int found=0;
    for(std::size_t j=0;j<p[i].heroes.size();++j) if(p[i].heroes[j].hero==k&&p[i].heroes[j].alive){
        if(found) throw std::runtime_error("有同名英雄，请用英雄编号。");
        found=static_cast<int>(j)+1;
    }
    if(!found) throw std::runtime_error("你没有这名可用英雄。");
    return found;
}
void Game::chooseHeroes(int i,Hero a,Hero b) {
    if(a!=Hero::Warrior&&a!=Hero::Priest) throw std::runtime_error("第一位选战士或牧师。");
    if(b!=Hero::Wizard&&b!=Hero::Scientist) throw std::runtime_error("第二位选巫师或科学家。");
    if(phase!=Phase::Lobby || !p[i].heroes.empty()) throw std::runtime_error("此时不能重选英雄。");
    p[i].heroes={{a,true,0},{b,true,0}};
}
void Game::exchange(int i,const std::vector<int>& toP,const std::vector<int>& toH) {
    auto& x=p[i];
    std::set<int> unique;
    for(int id:toP) if(!inHand(i,id)||!unique.insert(id).second) throw std::runtime_error("放入保护位的牌不在手牌中，或选重了。");
    for(int id:toH) if(!lifecycle_contains(x.protection,id)||!unique.insert(id).second) throw std::runtime_error("取回的牌不在保护位，或选重了。");
    const auto size=x.protection.size()+toP.size()-toH.size();
    const int cap=((phase==Phase::Cleanup && x.cleanupDone)?nextProtectLimit(i):protectLimit(i));
    if(size>static_cast<std::size_t>(cap)) throw std::runtime_error("保护位不足。");
    for(int id:toP){ lifecycle_erase(x.hand,id); x.protection.push_back(id); }
    for(int id:toH){ lifecycle_erase(x.protection,id); x.hand.push_back(id); }
}
void Game::move(int i,int id,bool protect) { if(protect) exchange(i,{id},{}); else exchange(i,{},{id}); }
void Game::drawCard(int i,int id){
    auto& c=cards.at(static_cast<std::size_t>(id)); c.freshRound=round; c.revealed=false; c.discardDrawChain=false;
    if(c.kind==Kind::Mine){
        throwAway(id);
        say(p[i].name+" 摸到土豆地雷，占一个摸牌名额。");
        hurt(i,15,Damage::Mechanic,"土豆地雷");
    } else p[i].hand.push_back(id);
}
void Game::drawMore(int i,int id){
    if(phase!=Phase::Draw||p[i].drawDone||!owns(i,id)||cards[id].kind!=Kind::DrawMore)
        throw std::runtime_error("只能在尚未确认的摸牌阶段使用自己的偷子。");
    auto& x=p[i];
    const bool fresh=cards[id].freshRound==round;
    const bool chain=fresh&&cards[id].discardDrawChain;
    if(deck.empty()&&!chain) throw std::runtime_error("牌堆已空，不能从零张开始使用偷子。");
    removeOwned(i,id);
    auto drawTopOrDiscard=[&] {
        if(!deck.empty()){const int next=deck.back();deck.pop_back();drawCard(i,next);return;}
        if(discard.empty()){say(p[i].name+" 使用偷子，但弃牌堆没有额外可取的牌。");return;}
        std::uniform_int_distribution<std::size_t> pick(0,discard.size()-1);
        auto it=discard.begin()+static_cast<std::ptrdiff_t>(pick(rng)); const int next=*it;
        discard.erase(it); drawCard(i,next);
        if(cards[next].kind==Kind::DrawMore&&inHand(i,next)) cards[next].discardDrawChain=true;
    };
    if(fresh) drawTopOrDiscard();
    drawTopOrDiscard();
    throwAway(id); ++x.handLimit;
    say(p[i].name+" 使用偷子，本轮摸牌手牌上限为 "+std::to_string(x.handLimit)+"。");
}
void Game::beginRound(){
    if(deck.size()<10){checkGameOver(true);return;}
    ++round;
    phase=Phase::Draw; actor=first;
    for(auto& q:p){
        q.drawDone=false; q.cleanupDone=false; q.optionalDiscard=false; q.playedThisTurn=false; q.handLimit=5;
        q.pearlUntil.erase(std::remove_if(q.pearlUntil.begin(),q.pearlUntil.end(),[&](int n){return n<round;}),q.pearlUntil.end());
    }
    std::array<int,10> deal{0,0,0,0,0,1,1,1,1,1};
    std::shuffle(deal.begin(),deal.end(),rng);
    say("第 "+std::to_string(round)+" 轮：双方各有5个基础摸牌名额。");
    for(int i:deal){const int id=deck.back();deck.pop_back();drawCard(i,id);}
}
bool Game::canFinal(int i) const{
    auto has=[&](const std::vector<int>& z){return std::any_of(z.begin(),z.end(),[&](int id){return isAttack(cards[id].kind)||isDefense(cards[id].kind);});};
    return has(p[i].hand)||has(p[i].protection);
}
bool Game::hasLegal(int i) const{
    if(canFinal(i)) return true;
    const auto& q=p[i];
    if(!q.sacrificed&&q.hp<55&&std::any_of(q.heroes.begin(),q.heroes.end(),[](HeroSlot h){return h.alive&&!h.egg;})) return true;
    const auto consider=[&](int id){
        const Kind k=cards[id].kind;
        if(freeDiscard(k)) return true;
        if(k==Kind::Half) return !q.effectUsed;
        if(k==Kind::Revenge) return !q.playedKind[static_cast<unsigned>(k)];
        if(k==Kind::Pearl||k==Kind::Pill||k==Kind::Bomb8848) return true;
        if(k==Kind::Copy){
            const auto target=[&](int x){const Kind t=cards[x].kind;return x!=id&&t!=Kind::Copy&&t!=Kind::Pill&&t!=Kind::Pearl;};
            return std::any_of(q.hand.begin(),q.hand.end(),target)||std::any_of(q.protection.begin(),q.protection.end(),target);
        }
        if(isSkill(k)) return std::any_of(q.heroes.begin(),q.heroes.end(),[&](HeroSlot h){
            if(!h.alive) return false;
            if(h.hero==Hero::Warrior) return rank(k)==2;
            if(h.hero==Hero::Priest) return rank(k)!=1;
            return true;
        });
        return false;
    };
    return std::any_of(q.hand.begin(),q.hand.end(),consider)||std::any_of(q.protection.begin(),q.protection.end(),consider);
}
void Game::beginTurn(int i){
    int skipped=0;
    for(;;){
        phase=Phase::Play; actor=i; ++turn;
        auto& q=p[i]; q.effectUsed=false; q.playedThisTurn=false; q.skillFired={}; q.playedKind={};
        if(p[0].hand.empty()||p[1].hand.empty()){
            int out=p[0].hand.empty()&&p[1].hand.empty()?i:p[0].hand.empty()?0:1;
            beginCleanup(1-out);return;
        }
        if(hasLegal(i)){say("轮到 "+p[i].name+" 出牌。");return;}
        say(p[i].name+" 没有合法出牌，由系统结束这一回合。");
        finishWizard(i);
        if(++skipped==2){beginCleanup(1-i);return;}
        i=1-i;
    }
}
void Game::beginCleanup(int next,bool magic){
    phase=Phase::Cleanup; nextFirst=next; magicCleanup=magic;
    for(auto& q:p) q.cleanupDone=false;
    wantsSacrifice={false,false}; sacrificeSlot={0,0};
    say("进入轮末整理。");
}
void Game::notePreview(int whose,std::string item) {
    if(previewing) previewEvents[whose].push_back(std::move(item));
}
void Game::endTurn(int i){
    finishWizard(i);
    p[i].playedThisTurn=false;
    p[i].incomingAttack=p[i].incomingMechanic=p[i].incomingAttackHealed=0;
    if(p[0].hand.empty()||p[1].hand.empty()){
        int out=p[0].hand.empty()&&p[1].hand.empty()?i:p[0].hand.empty()?0:1;
        // The preview may enter cleanup, but never completes it.
        beginCleanup(1-out);
    } else if(!previewing) beginTurn(1-i);
}
void Game::afterAction(int i){
    if(phase==Phase::Play && (p[0].hand.empty()||p[1].hand.empty())){
        resolveAuxDamage(i); endTurn(i);
    } else if(phase==Phase::Play&&!hasLegal(i)) {
        resolveAuxDamage(i); endTurn(i);
    }
}
void Game::checkGameOver(bool exhausted){
    if(!exhausted && p[0].hp>0 && p[1].hp>0) return;
    if(p[0].hp==p[1].hp){
        phase=Phase::DuelVote; votes={-1,-1};
        say("双方 HP 相同，请投票选择和局或加赛。"); return;
    }
    phase=Phase::Done; winner=p[0].hp>p[1].hp?0:1;
    say(p[winner].name+" 获胜。");
}
void Game::completeCleanup(){
    for(auto& x:p){for(int id:x.hand) throwAway(id); x.hand.clear();}
    for(int i=0;i<2;++i){
        int n=p[i].cherry; p[i].cherry=0;
        for(int j=0;j<n;++j) hurt(i,40,Damage::Code,"樱桃炸弹");
    }
    first=nextFirst;
    const bool exhausted=deck.size()<10;
    checkGameOver(exhausted);
    if(phase!=Phase::Done&&phase!=Phase::DuelVote) beginRound();
}
Result Game::act(int i,std::string_view line){
    try{
        if(i<0||i>1) throw std::runtime_error("玩家位置无效。");
        Game next=*this;
        auto words=lifecycle_tokens(line);
        const bool preview=!words.empty()&&words.front()=="preview";
        if(preview) {
            words.front()="final";
            next.previewing=true;
            next.previewEvents={};
        }
        next.execute(i,words); next.checkInvariants();
        if(preview) {
            std::ostringstream result;
            result<<"预览（尚未出牌）";
            const bool guessing=next.phase==Phase::Guess||next.phase==Phase::ChooseGuess;
            for(int seat:{i,1-i}){
                result<<"\n"<<(seat==i?"你":"对手")<<"：当前 HP "<<p[seat].hp<<"，预计 HP ";
                if(guessing)result<<"待猜牌后结算";
                else result<<next.p[seat].hp;
            }
            if(guessing) {
                result<<"\n待结算，须先让对手猜牌，尚不能确定 HP（伤害、抵御与回复）。";
            } else {
                for(int seat:{i,1-i}) {
                    result<<"\n"<<(seat==i?"你":"对手")<<"：";
                    if(next.previewEvents[seat].empty()) result<<" 没有本次立即结算的 HP 变化。";
                    else for(const auto& item:next.previewEvents[seat]) result<<"\n  "<<item;
                }
                if(next.p[i].delayed.size()>0) result<<"\n高ping战神挂起的效果须等后续实际提交第二批才结算。";
                if(next.phase==Phase::Cleanup && !p[i].hand.empty() && next.p[i].hand.empty()) {
                    result<<"\n确认出牌后，你的手牌会用完，本轮将进入轮末整理。";
                    if(p[i].cherry>0 || p[1-i].cherry>0)
                        result<<"\n轮末待结算的樱桃炸弹：你 "<<p[i].cherry<<" 枚，对手 "<<p[1-i].cherry<<" 枚。"
                              <<"这部分伤害未计入上面的预计 HP。";
                }
            }
            return {true,result.str()};
        }
        *this=std::move(next); return {true,{}};
    } catch(const std::exception& e){return {false,e.what()};}
}
void Game::execute(int i,const std::vector<std::string>& words){
    if(words.empty()) throw std::runtime_error("请输入操作；输入 help 查看用法。");
    const auto& c=words[0];
    const std::vector<std::string> a(words.begin()+1,words.end());
    auto& q=p[i];
    auto need=[&](bool ok,const char* why){if(!ok) throw std::runtime_error(why);};
    auto id=[&](std::size_t n){return readInt(a.at(n),1,static_cast<int>(cards.size())-1);};
    auto vargs=[&](std::size_t n){return std::vector<std::string>(a.begin()+static_cast<std::ptrdiff_t>(n),a.end());};
    auto startRps=[&](int reason){rpsReason=reason; rps={-1,-1}; rpsWins={0,0}; phase=Phase::DuelRps;};
    if(c=="help"||c=="show") return;
    if(phase==Phase::Done) throw std::runtime_error("本局已经结束。");
    if(c=="quit"||c=="surrender"){
        requireArgCount(a,0,0); winner=1-i;phase=Phase::Done;say(q.name+" 投降。"+p[winner].name+" 获胜。");return;
    }
    if(phase==Phase::Lobby){
        if(c=="heroes"){requireArgCount(a,2,2);chooseHeroes(i,readHero(a[0]),readHero(a[1]));return;}
        need(i==0,"只有 A 可以设置开局。");
        if(c=="first"){requireArgCount(a,1,1);need(a[0]=="A"||a[0]=="B"||a[0]=="a"||a[0]=="b","先手只能是 A 或 B。"); first=(a[0]=="B"||a[0]=="b")?1:0;actor=first;return;}
        if(c=="hp"){requireArgCount(a,1,2);initialHP=readInt(a[0],1,10000);maxHP=a.size()==2?readInt(a[1],initialHP,10000):initialHP;for(auto& x:p)x.hp=initialHP;return;}
        if(c=="start"){requireArgCount(a,0,0);need(!p[0].heroes.empty()&&!p[1].heroes.empty(),"双方都要先选英雄。");for(auto& x:p)x.hp=initialHP;beginRound();return;}
        throw std::runtime_error("开局可用 heroes、first、hp、start。");
    }
    if(phase==Phase::PearlPick){
        need(i==magicTarget&&c=="pearltake","请由灵珠使用者选择一张弃牌：pearltake 牌号。");
        requireArgCount(a,1,1);
        const int pearl=pearlPickCard;
        phase=Phase::Draw; pearlPickCard=0;
        offerOrPlayPearlPill(i,pearl,a);
        return;
    }
    if(phase==Phase::OfferCombo){
        need(c=="combo"&&comboActor==i,"请由出牌者回答 combo yes 或 combo no。");
        requireArgCount(a,1,1); need(a[0]=="yes"||a[0]=="no","请输入 combo yes 或 combo no。");
        completeCombo(i,a[0]=="yes"); return;
    }
    if(phase==Phase::ChooseGuess){
        need(c=="choose","请先选择让对手猜的牌。");requireArgCount(a,1,1);chooseGuess(i,readInt(a[0],1,100));return;
    }
    if(phase==Phase::Guess){
        need(c=="guess","请先完成这次猜牌。");requireArgCount(a,1,1);answerGuess(i,readInt(a[0],1,3));return;
    }
    if(phase==Phase::DuelVote){
        need(c=="vote","本局同分，请用 vote draw 或 vote extra 投票。");
        requireArgCount(a,1,1);need(a[0]=="draw"||a[0]=="extra","请输入 vote draw 或 vote extra。");
        need(votes[i]==-1,"你已投票。"); votes[i]=a[0]=="draw"?0:1;
        if(votes[0]>=0&&votes[1]>=0){
            if(votes[0]!=votes[1]) startRps(1);
            else if(votes[0]==1) startRps(2);
            else {winner=-1;phase=Phase::Done;say("双方同意和局。");}
        }return;
    }
    if(phase==Phase::DuelRps){
        need(c=="rps","请用 rps rock|paper|scissors 猜拳。");requireArgCount(a,1,1);
        need(rps[i]==-1,"本次猜拳你已出手。");
        if(a[0]=="rock")rps[i]=0;else if(a[0]=="paper")rps[i]=1;else if(a[0]=="scissors")rps[i]=2;
        else throw std::runtime_error("请用 rps rock|paper|scissors。");
        if(rps[0]>=0&&rps[1]>=0){
            int diff=(rps[0]-rps[1]+3)%3;
            if(diff!=0) ++rpsWins[diff==1?0:1];
            rps={-1,-1};
            const int w=rpsWins[0]>=3?0:rpsWins[1]>=3?1:-1;
            say("猜拳比分 "+std::to_string(rpsWins[0])+":"+std::to_string(rpsWins[1])+"。");
            if(w>=0){
                if(rpsReason==3){
                    phase=Phase::Cleanup;
                    if(wantsSacrifice[w]) useSacrifice(w,sacrificeSlot[w]);
                    if(wantsSacrifice[1-w]) useSacrifice(1-w,sacrificeSlot[1-w]);
                    wantsSacrifice={false,false}; completeCleanup();
                } else {phase=Phase::DuelSetup;actor=w;duelSetup=rpsReason==2;}
            }
        }return;
    }
    if(phase==Phase::DuelSetup){
        need(i==actor,"由猜拳胜者选择。");
        if(!duelSetup){
            need(c=="vote","猜拳胜者请用 vote draw 或 vote extra。");
            requireArgCount(a,1,1);
            if(a[0]=="extra")startRps(2);
            else if(a[0]=="draw"){winner=-1;phase=Phase::Done;say("猜拳胜者选择和局。");}
            else throw std::runtime_error("请输入 vote draw 或 vote extra。");
            return;
        }
        need(c=="extra","请输入 extra HP 目标牌数。"); requireArgCount(a,2,2);
        int hp=readInt(a[0],5,50), n=readInt(a[1],15,75);
        need(hp%5==0,"加赛 HP 必须为5的倍数。");
        need(hp<=maxHP,"加赛初始 HP 不能超过本局原有 HP 上限。");
        need(n>=static_cast<int>(deck.size())&&n<=static_cast<int>(deck.size()+discard.size()),"无法从弃牌堆补到指定张数。");
        std::shuffle(discard.begin(),discard.end(),rng);
        while(deck.size()<static_cast<std::size_t>(n)){deck.push_back(discard.back());discard.pop_back();}
        std::shuffle(deck.begin(),deck.end(),rng);
        for(auto& x:p)x.hp=hp;
        beginRound();return;
    }
    const bool startDraw=phase==Phase::Draw;
    const bool play=phase==Phase::Play;
    const bool clean=phase==Phase::Cleanup;
    const bool magic=phase==Phase::MagicManage;
    if(c=="drawmove"||c=="move"||c=="exchange"||c=="drawexchange"){
        const bool drawcmd=c=="drawmove"||c=="drawexchange";
        need(startDraw==drawcmd,"摸牌阶段调整请用 drawmove 或 drawexchange；阶段已结束不会补办。");
        need(startDraw||clean||(play&&i==actor)||(magic&&i==magicActor&&!magicPickOpen),"现在不能调整保护位。");
        if(clean&&magicCleanup){
            need(c=="move"&&!q.cleanupDone&&i!=magicActor&&q.protection.size()>static_cast<std::size_t>(nextProtectLimit(i)),"这里仅可取回超额保护牌。");
            requireArgCount(a,1,1);need(lifecycle_contains(q.protection,id(0)),"请从保护位取回一张牌。");
        }
        if(c=="move"||c=="drawmove"){requireArgCount(a,1,1);int card=id(0);move(i,card,inHand(i,card));}
        else {
            std::vector<int> put,get;
            bool sep=false;
            for(const auto& token:a){
                if(token=="/"){need(!sep,"exchange 只能有一个分隔符 /。");sep=true;}
                else (sep?get:put).push_back(readInt(token,1,static_cast<int>(cards.size())-1));
            }
            need(sep&&(!put.empty()||!get.empty()),"用法：exchange 放入的牌号 / 取回的牌号。");
            exchange(i,put,get);
        }
        if(play) afterAction(i);
        return;
    }
    if(startDraw){
        if(c=="discard"){requireArgCount(a,1,1);need(!q.drawDone&&!q.optionalDiscard&&owns(i,id(0)),"摸牌阶段只能任选弃一次，确认后不能弃。");useUp(i,id(0));q.optionalDiscard=true;return;}
        if(c=="use"){
            requireArgCount(a,1,2);need(owns(i,id(0)),"你没有这张牌。");
            if(cards[id(0)].kind==Kind::DrawMore){requireArgCount(a,1,1);drawMore(i,id(0));}
            else if(cards[id(0)].kind==Kind::Pearl)offerOrPlayPearlPill(i,id(0),vargs(1));
            else throw std::runtime_error("这张牌不能在摸牌阶段使用。");
            return;
        }
        need(c=="done","摸牌阶段可用 done、use、discard、drawmove、drawexchange。");
        requireArgCount(a,0,1);need(!q.drawDone,"你已完成摸牌。");
        if(!a.empty()){need(!q.optionalDiscard&&owns(i,id(0)),"本轮已用过任选弃牌，或你没有这张牌。");useUp(i,id(0));q.optionalDiscard=true;}
        need(q.hand.size()<=static_cast<std::size_t>(q.handLimit),"确认前请先把手牌调回上限。");
        q.drawDone=true;
        if(p[0].drawDone&&p[1].drawDone)beginTurn(first);
        return;
    }
    if(magic){
        need(i==magicActor,"只有魔丸使用者可以操作。");
        if(c=="magictake"){requireArgCount(a,1,1);finishPillPick(i,id(0));return;}
        need(c=="magicdone","请用 magictake 牌号选牌，或用 magicdone 完成调整。");
        requireArgCount(a,0,0);endPill(i);return;
    }
    if(clean){
        if(c=="sacrifice"){
            requireArgCount(a,1,1);need(!magicCleanup&&!q.sacrificed&&!wantsSacrifice[i]&&q.hp<55,"现在不能献祭。");
            int slot=availableHero(i,a[0]);need(q.heroes[slot-1].egg==0,"临时英雄不能献祭。");
            wantsSacrifice[i]=true;sacrificeSlot[i]=slot;return;
        }
        need(c=="done","整理时可调整保护牌、登记献祭或输入 done。");
        requireArgCount(a,0,0);
        need(!q.cleanupDone,"你已确认整理。");
        need(q.protection.size()<=static_cast<std::size_t>(nextProtectLimit(i)),"请先腾出即将到期的额外保护位。");
        q.cleanupDone=true;
        if(p[0].cleanupDone&&p[1].cleanupDone){
            const bool orderMatters=wantsSacrifice[0]&&wantsSacrifice[1]&&p[0].hp!=p[1].hp&&
                p[0].heroes[sacrificeSlot[0]-1].hero==Hero::Wizard&&p[1].heroes[sacrificeSlot[1]-1].hero==Hero::Wizard;
            if(orderMatters)startRps(3);
            else {
                for(int seat=0;seat<2;++seat)if(wantsSacrifice[seat])useSacrifice(seat,sacrificeSlot[seat]);
                wantsSacrifice={false,false};completeCleanup();
            }
        }return;
    }
    need(play&&i==actor,"现在不是你的出牌回合。");
    if(c=="end"){
        requireArgCount(a,0,0);
        need(q.playedThisTurn,"本回合还没有实际出牌，不能主动结束。");
        resolveAuxDamage(i);
        endTurn(i);
        return;
    }
    if(c=="final"){requireArgCount(a,1,12);submitFinal(i,a);return;}
    if(c=="sacrifice"){requireArgCount(a,1,1);useSacrifice(i,availableHero(i,a[0]));return;}
    if(c=="discard"){
        requireArgCount(a,1,1);need(owns(i,id(0))&&freeDiscard(cards[id(0)].kind),"这张牌不能随时丢弃。");
        useUp(i,id(0));say(q.name+" 丢弃一张允许自由丢弃的牌。");afterAction(i);return;
    }
    if(c=="skill"){
        requireArgCount(a,2,6); int card=id(0);need(owns(i,card)&&isSkill(cards[card].kind),"需要一张自己的技能牌。");
        useSkill(i,card,availableHero(i,a[1]),vargs(2)); return;
    }
    if(c=="use"){
        requireArgCount(a,1,6);int card=id(0);need(owns(i,card),"你没有这张牌。");
        useMechanic(i,card,vargs(1));return;
    }
    throw std::runtime_error("出牌可用 use、skill、final、end、sacrifice、discard、move、exchange。");
}
void Game::checkInvariants() const {
    if(cards.size()!=76) throw std::logic_error("牌组数量不对。");
    std::array<int,76> seen{};
    auto put=[&](int id){if(id<1||id>75||++seen[id]!=1)throw std::logic_error("同一张牌不能同时在两个位置。");};
    for(int id:deck) put(id);
    for(int id:discard) put(id);
    for(const auto& x:p){
        if(x.hp>maxHP || x.shield<0) throw std::logic_error("玩家状态超出范围。");
        for(int id:x.hand) put(id);
        for(int id:x.protection) put(id);
        for(const auto& h:x.heroes) if(h.alive&&h.egg) put(h.egg);
    }
    for(int i=1;i<=75;++i)if(seen[i]!=1)throw std::logic_error("有一张牌没有所在位置。");
}
int Game::focused() const {
    if(phase==Phase::Done)return -1;
    if(phase==Phase::Lobby){if(p[0].heroes.empty())return 0;if(p[1].heroes.empty())return 1;return 0;}
    if(phase==Phase::Draw||phase==Phase::Cleanup){
        bool a=phase==Phase::Draw?p[0].drawDone:p[0].cleanupDone;
        return a?1:0;
    }
    if(phase==Phase::DuelVote)return votes[0]<0?0:1;
    if(phase==Phase::DuelRps)return rps[0]<0?0:1;
    if(phase==Phase::PearlPick)return magicTarget;
    if(phase==Phase::MagicManage)return magicActor;
    if(phase==Phase::OfferCombo)return comboActor;
    if(phase==Phase::ChooseGuess)return pending.player;
    if(phase==Phase::Guess)return 1-pending.player;
    return actor;
}
std::string Game::battleLog(const std::string& command) const {
    const auto words=lifecycle_tokens(command);
    constexpr std::size_t perPage=8;
    const auto pages=std::max<std::size_t>(1,(events.size()+perPage-1)/perPage);
    std::size_t page=1;
    if(words.size()==2){
        const auto& s=words[1];
        const auto result=std::from_chars(s.data(),s.data()+s.size(),page);
        if(result.ec!=std::errc{}||result.ptr!=s.data()+s.size())page=0;
    }
    if(words.size()>2||page==0||page>pages)
        throw std::runtime_error("输入 log 查看最新战报，或输入 log 页码。页码范围：1 至 "+std::to_string(pages)+"。");
    std::ostringstream out;
    out<<"公开战报（第 "<<page<<" / "<<pages<<" 页）\n";
    const auto end=events.size()-(page-1)*perPage;
    const auto from=end>perPage?end-perPage:0;
    if(end==from)out<<"  本局还没有战报。\n";
    for(std::size_t j=from;j<end;++j)out<<"  "<<events[j]<<"\n";
    out<<"回车返回牌桌。";
    if(pages>1)out<<"输入 log 页码查看其他页，第 1 页最新。";
    return out.str();
}
std::string Game::view(int i) const {
    if(i<0||i>1)return {};
    const auto& q=p[i];
    const auto& e=p[1-i];
    std::ostringstream o;
    o<<"卡牌王 1.2 CLI | 第 "<<round<<" 轮，第 "<<turn<<" 回合 | 牌堆 "<<deck.size()<<" 张，弃牌堆 "<<discard.size()<<" 张\n";
    int current=-1;
    if(phase==Phase::Play) current=actor;
    else if(phase==Phase::OfferCombo) current=comboActor;
    else if(phase==Phase::MagicManage) current=magicActor;
    else if(phase==Phase::ChooseGuess||phase==Phase::Guess) current=pending.player;
    const auto status=[&](const Player& x,int seat){
        o<<"  "<<x.name<<"：HP "<<x.hp<<"/"<<maxHP<<", 牧师抵御 "<<x.shield<<" 次";
        if(x.cherry)o<<"，樱桃炸弹 "<<x.cherry<<" 枚";
        if(x.blockSkill)o<<"，下一次符合条件的技能受限";
        if(x.guessReady)o<<"，等待猜牌";
        if(seat==current)o<<" ← 当前出牌";
        o<<"\n  英雄：";
        for(std::size_t j=0;j<x.heroes.size();++j){const auto& h=x.heroes[j];o<<" ["<<j+1<<"]"<<heroName(h.hero);if(h.egg)o<<"（临时）";if(!h.alive)o<<"（已离场）";}
        o<<"\n";
    };
    status(q,i);status(e,1-i);
    auto zone=[&](const char* title,const std::vector<int>& z,bool own,bool all=false){
        o<<title<<"（"<<z.size()<<"）:";
        if(z.empty()){o<<" 无\n";return;}
        std::vector<int> sorted=z;
        std::sort(sorted.begin(),sorted.end(),[&](int a,int b){return cards[a].kind!=cards[b].kind?cards[a].kind<cards[b].kind:a<b;});
        std::size_t hidden=0;
        for(int card:sorted){
            if(own||all||cards[card].revealed)o<<" #"<<card<<" "<<info(cards[card].kind).name<<"；";
            else ++hidden;
        }
        if(hidden)o<<" "<<hidden<<" 张背面朝上";
        o<<"\n";
    };
    zone("你的手牌",q.hand,true);zone("你的保护位",q.protection,true);
    zone("对手手牌",e.hand,false);zone("对手保护位",e.protection,false);
    switch(phase){
    case Phase::Lobby:
        o<<"开局：heroes warrior|priest wizard|scientist；A 可设 first A|B、hp 初始值 [上限]，双方选好后 start。\n";break;
    case Phase::Draw:
        o<<"摸牌：手牌上限 "<<q.handLimit<<"，保护容量 "<<protectLimit(i)<<"；"<<(q.drawDone?"你已确认。":"可以使用偷子、任选弃一张，再 done。")<<"\n";
        o<<"保护位用 drawmove 牌号 或 drawexchange 放入的牌号 / 取回的牌号。\n";
        break;
    case Phase::PearlPick:
        if(i==magicTarget){
            zone("灵珠可选的弃牌",discard,true);
            o<<"必须选一张：pearltake 牌号。\n";
        }else o<<"等待对手完成灵珠选牌。\n";
        break;
    case Phase::Play: {
        o<<"轮到 "<<p[actor].name<<" 出牌。\n";
        if(actor!=i)break;
        o<<"use 牌号 [参数]；skill 牌号 英雄号 [目标]；final 牌号 [牌号 或 牌号:英雄号] 提交第二批；sacrifice 英雄号。\n";
        o<<"想先核对伤害可用 preview，跟 final 用相同的参数。\n";
        o<<"move 牌号 切换保护位，exchange 放入的牌号 / 取回的牌号，discard 牌号 丢弃允许自由丢弃的牌。\n";
        if(q.playedThisTurn)o<<"本回合已实际出牌：end 可直接结束，不提交第二批。\n";
        else o<<"还未实际出牌，不能主动结束；也可以直接用 final 提交第二批。\n";
        if(q.effectUsed)o<<"本回合已使用一张效果牌。\n";
        if(q.pending8848)o<<"8848 待结算机制伤害："<<q.pending8848<<"。\n";
        break;
    }
    case Phase::OfferCombo: if(comboActor==i)o<<"可以一并使用灵珠和魔丸：combo yes；只使用选中的牌：combo no。\n";else o<<"等待对手选择用牌方式。\n";break;
    case Phase::MagicManage:
        if(magicActor==i && magicPickOpen){
            zone("已付费用，可选的对手保护牌",e.protection,false,true);
            o<<"请输入 magictake 牌号。\n";
        }else if(magicActor==i)o<<"魔丸：用 move 或 exchange 调整保护位，再输入 magicdone。\n";
        else o<<"等待魔丸使用者完成操作。\n";
        break;
    case Phase::ChooseGuess:
        if(pending.player==i){o<<"选一张牌供对手猜：choose 序号。\n";for(std::size_t j=0;j<pending.guessChoices.size();++j)o<<" "<<j+1<<": "<<info(pending.guessChoices[j]).name<<"\n";}
        else o<<"等待对方从此次结算的牌中选择猜牌对象。\n";
        break;
    case Phase::Guess:
        if(pending.player!=i && pending.guessIndex>=0 && static_cast<std::size_t>(pending.guessIndex)<pending.guessChoices.size()){
            const auto k=pending.guessChoices[pending.guessIndex];o<<"待猜牌类别："<<(isDefense(k)?"防守":k>=Kind::Dual1&&k<=Kind::Dual3?"双向攻击":"攻击")<<"。请输入 guess 1|2|3。\n";
        }else o<<"等待对方猜等级。\n";
        break;
    case Phase::Cleanup:
        o<<"轮末整理。如果还有下一轮，由 "<<p[nextFirst].name<<" 先手，保护位容量为 "<<nextProtectLimit(i)<<"。\n";
        if(wantsSacrifice[i])o<<"已登记献祭，将在双方整理完成后处理。\n";
        if(q.cleanupDone)o<<"你已完成整理，正在等待对手。\n";
        else{
            if(magicCleanup)o<<"魔丸结束后的容量检查：只允许取回超额的保护牌。\n";
            else o<<"move 或 exchange 调整保护位；符合条件时可 sacrifice 英雄号。\n";
            o<<"按 Ctrl+G 或输入 done 完成整理。\n";
        }
        break;
    case Phase::DuelVote:o<<"请用 vote draw 或 vote extra 投票。\n";break;
    case Phase::DuelRps:o<<"猜拳五局三胜：rps rock|paper|scissors。\n";break;
    case Phase::DuelSetup: if(i==actor)o<<(duelSetup?"猜拳胜者设置加赛：extra HP 目标牌数。\n":"猜拳胜者选择：vote draw 或 vote extra。\n");else o<<"等待猜拳胜者选择。\n";break;
    case Phase::Done:o<<(winner<0?"结果：和局。\n":"结果："+p[winner].name+" 获胜。\n");break;
    }
    o<<"最近结算：\n";
    const std::size_t from=events.size()>12?events.size()-12:0;
    for(std::size_t j=from;j<events.size();++j)o<<"  "<<events[j]<<"\n";
    return o.str();
}
}
