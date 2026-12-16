#include "game.hpp"
#include <algorithm>
#include <charconv>
#include <cmath>
#include <stdexcept>
#include <string>
#include <vector>

namespace kpw {
namespace {
void require_mech(bool ok, const char* message) {
    if (!ok) throw std::runtime_error(message);
}
bool has_id(const std::vector<int>& cards, int id) {
    return std::find(cards.begin(), cards.end(), id) != cards.end();
}
void remove_id(std::vector<int>& cards, int id) {
    const auto it = std::find(cards.begin(), cards.end(), id);
    if (it != cards.end()) cards.erase(it);
}
int mech_id(std::string_view word) {
    if (!word.empty() && word.front() == '#') word.remove_prefix(1);
    int id = 0;
    require_mech(!word.empty(), "缺少牌号。");
    const auto parsed = std::from_chars(word.data(), word.data()+word.size(), id);
    require_mech(parsed.ec == std::errc{} && parsed.ptr == word.data()+word.size() && id > 0,
                 "牌号应是正整数。");
    return id;
}
int ceil_five_average(int a, int b) {
    const long long n = static_cast<long long>(a) + b;
    return static_cast<int>((n > 0 ? (n + 9) / 10 : n / 10) * 5);
}
}

int Game::pickHand(int target, std::string_view choice) {
    if (choice!="blind" && choice!="暗牌") {
        const int id=mech_id(choice);
        require_mech(inHand(target,id) && cards.at(id).revealed, "只能直接指定已经公开的手牌；选暗牌请用 blind。");
        return id;
    }
    std::vector<int> hidden;
    for (const int id : p[target].hand) if (!cards[id].revealed) hidden.push_back(id);
    require_mech(!hidden.empty(), "对手没有暗牌，请指定一张已经公开的牌。");
    return hidden[std::uniform_int_distribution<std::size_t>(0,hidden.size()-1)(rng)];
}

void Game::takeCard(int player,int target,int id,bool fromProtection) {
    auto& zone=fromProtection ? p[target].protection : p[target].hand;
    require_mech(has_id(zone,id), "指定的卡牌不在那个牌区。");
    const auto kind=cards[id].kind;
    remove_id(zone,id);
    p[target].lastStolenTurn=turn;
    if (kind==Kind::Bomb8848) {
        throwAway(id);
        hurt(player,20,Damage::Mechanic,"拿到8848时爆炸");
    } else {
        cards[id].revealed=false;
        cards[id].freshRound=0;
        p[player].hand.push_back(id);
        say(p[player].name+"从"+p[target].name+(fromProtection ? "的保护位拿走一张牌。" : "的手牌拿走一张牌。"));
    }
}

void Game::offerOrPlayPearlPill(int player,int id,const std::vector<std::string>& args) {
    const auto kind=cards.at(id).kind;
    require_mech(owns(player,id) && (kind==Kind::Pearl || kind==Kind::Pill), "请选择自己持有的灵珠或魔丸。");
    if (phase==Phase::Draw) {
        requireArgCount(args,0,1);
        require_mech(kind==Kind::Pearl && player==magicTarget && round==magicRound && !p[player].drawDone,
                     "只有受魔丸影响的一方能在尚未确认的下一轮摸牌期间使用灵珠。");
        require_mech(!discard.empty(), "弃牌堆没有可供灵珠选取的牌。");
        if(args.empty()){
            pearlPickCard=id;
            phase=Phase::PearlPick;
            return;
        }
        const auto taken=mech_id(args.front());
        require_mech(has_id(discard,taken), "必须指定弃牌堆中可选的一张牌。");
        remove_id(discard,taken);
        useUp(player,id);
        p[player].pearlUntil.push_back(round+1);
        ++p[player].handLimit;
        drawCard(player,taken);
        say(p[player].name+"在摸牌阶段打出灵珠。");
        return;
    }
    require_mech(phase==Phase::Play && actor==player, "轮到自己出牌时才能这样使用灵珠或魔丸。");
    const auto otherKind=kind==Kind::Pearl ? Kind::Pill : Kind::Pearl;
    int other=0;
    for (const auto& zone : {p[player].hand,p[player].protection}) {
        for (const int candidate : zone) if (cards[candidate].kind==otherKind) { other=candidate; break; }
        if (other) break;
    }
    if (other && args.empty()) {
        comboActor=player; comboFirst=id; comboOther=other; phase=Phase::OfferCombo;
        return;
    }
    if (!args.empty() && args[0]=="combo") {
        requireArgCount(args,1,1);
        require_mech(other!=0, "还需要持有另一张牌才能组合使用。");
        comboActor=player; comboFirst=id; comboOther=other; phase=Phase::OfferCombo;
        completeCombo(player,true);
        return;
    }
    std::vector<std::string> rest=args;
    if (!rest.empty() && rest[0]=="single") rest.erase(rest.begin());
    if (kind==Kind::Pearl) requireArgCount(rest,0,0);
    if (kind==Kind::Pill && args.empty() && p[1-player].lastPearlTurn==turn-1 &&
        !p[1-player].protection.empty()) {
        throw std::runtime_error("对手上一回合打过灵珠。输入 use 魔丸牌号 single 费用牌号，付费后查看并选一张对手保护牌；输入 use 魔丸牌号 single 则不取牌。");
    }
    useUp(player,id);
    p[player].playedThisTurn=true;
    if (kind==Kind::Pill) { startPill(player,rest); return; }
    p[player].pearlUntil.push_back(round+1);
    p[player].lastPearlTurn=turn;
    say(p[player].name+"单独打出灵珠：当前轮和下一轮各多一个保护位。");
    afterAction(player);
}

void Game::completeCombo(int player,bool combined) {
    require_mech(phase==Phase::OfferCombo && player==comboActor, "现在不能回答灵珠与魔丸的选择。");
    const int firstCard=comboFirst, secondCard=comboOther;
    require_mech(owns(player,firstCard) && owns(player,secondCard), "组合中的牌已不在可用牌区。");
    phase=Phase::Play; comboActor=-1; comboFirst=comboOther=0;
    if (!combined) { offerOrPlayPearlPill(player,firstCard,{"single"}); return; }
    useUp(player,firstCard);
    useUp(player,secondCard);
    p[player].playedThisTurn=true;
    say(p[player].name+"一并打出灵珠与魔丸；两张牌各自的效果不发动。");
    hurt(1-player,50,Damage::Code,"灵珠与魔丸");
    afterAction(player);
}

void Game::startPill(int player,const std::vector<std::string>& args) {
    require_mech(phase==Phase::Play && actor==player, "现在不能出魔丸。");
    requireArgCount(args,0,2);
    const int target=1-player;
    magicPickOpen=false;
    if (!args.empty()) {
        const int cost=mech_id(args[0]);
        require_mech(p[target].lastPearlTurn==turn-1, "只有对手上一回合打出灵珠，才能用魔丸拿保护牌。");
        require_mech(owns(player,cost) && !p[target].protection.empty(), "需要支付一张自己的牌，且对方须有保护牌。");
        useUp(player,cost);
        magicPickOpen=true;
    }
    magicActor=player; magicTarget=target; magicRound=round+1;
    phase=Phase::MagicManage;
    say(p[player].name+"单独打出魔丸。只有出牌者可以调整自己的保护牌。");
    if (args.size()==2) finishPillPick(player,mech_id(args[1]));
}

void Game::finishPillPick(int player,int picked) {
    require_mech(phase==Phase::MagicManage && player==magicActor && magicPickOpen,
                 "只有已支付费用的魔丸使用者能选取一张保护牌。");
    takeCard(player,magicTarget,picked,true);
    magicPickOpen=false;
}

void Game::endPill(int player) {
    require_mech(phase==Phase::MagicManage && player==magicActor, "只有打出普通魔丸的人能结束这个步骤。");
    require_mech(!magicPickOpen, "请先用 magictake 牌号选走一张对手保护牌。");
    require_mech(static_cast<int>(p[player].protection.size())<=nextProtectLimit(player),
                 "下轮保护位会减少，请腾出保护位。");
    resolveAuxDamage(player);
    finishWizard(player);
    const int target=1-player;
    beginCleanup(target,true);
    p[player].cleanupDone=true;
    if (static_cast<int>(p[target].protection.size())<=nextProtectLimit(target)) {
        p[target].cleanupDone=true;
        completeCleanup();
    } else {
        say("魔丸操作已结束。现在只有对手需要腾掉即将到期的额外保护位，不能另换保护牌或献祭。");
    }
}

void Game::useMechanic(int player,int id,const std::vector<std::string>& args) {
    require_mech(owns(player,id), "请选择自己的手牌或保护牌。");
    const Kind kind=cards.at(id).kind;
    if (kind==Kind::Pearl || kind==Kind::Pill) { offerOrPlayPearlPill(player,id,args); return; }
    if (kind==Kind::DrawMore) {
        requireArgCount(args,0,0);
        require_mech(phase==Phase::Draw && !p[player].drawDone, "偷子只能在尚未确认的摸牌阶段使用。");
        drawMore(player,id);
        return;
    }
    require_mech(phase==Phase::Play && actor==player, "现在不能使用这张牌。");
    if (kind==Kind::Half) {
        requireArgCount(args,0,0);
        require_mech(!p[player].effectUsed, "本回合已经使用了一张效果牌。");
        p[player].effectUsed=true;
        useUp(player,id);
        useHalf(player);
    } else if (kind==Kind::Steal) {
        requireArgCount(args,1,2);
        const int cost=mech_id(args.front());
        require_mech(cost!=id && owns(player,cost), "必须另选一张自己的牌作为费用。");
        const int taken=pickHand(1-player,args.size()==2 ? args[1] : "blind");
        useUp(player,id); useUp(player,cost);
        takeCard(player,1-player,taken,false);
    } else if (kind==Kind::Bomb8848) {
        requireArgCount(args,0,0);
        useUp(player,id);
        if (p[player].lastStolenTurn==turn-1) {
            p[player].pending8848+=15;
            say(p[player].name+"打出8848：15点机制伤害将在本回合结算。");
        } else say(p[player].name+"打出8848：这次没有伤害。");
    } else if (kind==Kind::Revenge) {
        requireArgCount(args,0,0);
        require_mech(!p[player].playedKind[static_cast<std::size_t>(Kind::Revenge)], "同一回合只能使用一张两败俱伤。");
        p[player].playedKind[static_cast<std::size_t>(Kind::Revenge)]=true;
        p[player].pendingRevenge+=revengeAmount(player);
        useUp(player,id);
        say(p[player].name+"打出两败俱伤。");
    } else if (kind==Kind::Copy) {
        requireArgCount(args,1,1);
        const int target=mech_id(args[0]);
        require_mech(id!=target && owns(player,target), "只能模仿自己持有的另一张牌。");
        const auto replacement=cards[target].kind;
        require_mech(replacement!=Kind::Pearl && replacement!=Kind::Pill && replacement!=Kind::Copy,
                     "不能模仿灵珠、魔丸或尚未变化的分身。");
        cards[id].kind=replacement;
        say(p[player].name+"使用分身。");
    } else if (kind==Kind::Eggplant) {
        requireArgCount(args,1,1);
        const int slot=availableHero(1-player,args[0]);
        const auto model=p[1-player].heroes.at(slot-1);
        require_mech(model.egg==0, "只能模仿未献祭的原始英雄。");
        removeOwned(player,id);
        p[player].heroes.push_back({model.hero,true,id});
        say(p[player].name+"的变身茄子变成临时"+heroName(model.hero)+"。");
    } else throw std::runtime_error("这张牌不在最终出牌之前单独使用。");
    // Pure transformation is not an actual first-batch card play in v1.2.
    if (kind!=Kind::Copy && kind!=Kind::Eggplant) p[player].playedThisTurn=true;
    afterAction(player);
}

bool Game::consumeSkill(int player,int id,int slot) {
    require_mech(owns(player,id) && isSkill(cards.at(id).kind), "请选择可用的技能牌。");
    require_mech(slot>0 && static_cast<std::size_t>(slot)<=p[player].heroes.size() &&
                 p[player].heroes[slot-1].alive, "指定的英雄不可用。");
    auto& hero=p[player].heroes[slot-1];
    const int skill=rank(cards[id].kind);
    const auto h=hero.hero;
    const bool exempt=(h==Hero::Warrior && (skill==1 || skill==3)) || (h==Hero::Priest && skill==1);
    const bool repeats=(h==Hero::Priest && skill==2) || (h==Hero::Wizard && skill==3);
    const std::string name=std::string(heroName(h))+"的"+std::to_string(skill)+"技能";
    useUp(player,id);
    if (hero.egg) {
        const int egg=hero.egg;
        hero.alive=false; hero.egg=0;
        throwAway(egg);
    }
    if (!exempt && p[player].blockSkill) {
        p[player].blockSkill=false;
        say(p[player].name+"的"+name+"被科学家的3技能阻止。");
        return false;
    }
    auto& fired=p[player].skillFired[static_cast<std::size_t>(h)][static_cast<std::size_t>(skill-1)];
    if (!repeats && fired) { say(name+"本回合已经生效，不重复计算。"); return false; }
    fired=true;
    say(p[player].name+"发动"+name+"。");
    return true;
}

void Game::useSkill(int player,int id,int slot,const std::vector<std::string>& args) {
    require_mech(phase==Phase::Play && actor==player && owns(player,id) && isSkill(cards.at(id).kind),
                 "现在不能单独使用这张技能牌。");
    require_mech(slot>0 && static_cast<std::size_t>(slot)<=p[player].heroes.size() &&
                 p[player].heroes[slot-1].alive, "指定的英雄不可用。");
    const Hero hero=p[player].heroes[slot-1].hero;
    const int skill=rank(cards[id].kind);
    require_mech(!((hero==Hero::Warrior && skill!=2) || (hero==Hero::Priest && skill==1)),
                 "这项技能只能随最终出牌使用。");
    requireArgCount(args,0,hero==Hero::Wizard && skill==3 ? 3 : 0);
    const bool effect=consumeSkill(player,id,slot);
    // A legal skill card counts as played even if its effect was blocked or repeated.
    p[player].playedThisTurn=true;
    if (!effect) { afterAction(player); return; }
    const int opponent=1-player;
    if (hero==Hero::Warrior) {
        for (const int c : p[opponent].hand) cards[c].revealed=true;
    } else if (hero==Hero::Priest) {
        if (skill==2) heal(player,35,"牧师的2技能"); else usePriestGuard(player);
    } else if (hero==Hero::Wizard) {
        if (skill==1) {
            if (!p[player].wizardReady) {
                p[player].wizardReady=true;
                p[player].wizardDamage=0;
                p[player].wizardCastTurn=turn;
            }
        } else if (skill==2) {
            const int hp=ceil_five_average(p[player].hp,p[opponent].hp);
            setHP(player,hp,"巫师的2技能"); setHP(opponent,hp,"巫师的2技能");
        } else {
            const std::size_t n=std::min<std::size_t>(3,p[opponent].hand.size());
            require_mech(args.size()<=n, "已没有足够手牌来满足这些选牌。");
            for (std::size_t i=0;i<n;++i) {
                bool hasHidden=false;
                for (const int other : p[opponent].hand) if (!cards[other].revealed) hasHidden=true;
                const int discarded=i<args.size() ? pickHand(opponent,args[i]) :
                    (hasHidden ? pickHand(opponent,"blind") : p[opponent].hand.front());
                useUp(opponent,discarded);
            }
            say(p[opponent].name+"按巫师的3技能弃掉"+std::to_string(n)+"张手牌。");
        }
    } else if (skill==1) p[player].guessReady=true;
    else if (skill==2) replayFinal(player);
    else p[opponent].blockSkill=true;
    afterAction(player);
}

void Game::useSacrifice(int player,int slot) {
    require_mech((phase==Phase::Play && actor==player) || phase==Phase::Cleanup, "此时不能献祭英雄。");
    require_mech(p[player].hp<55 && !p[player].sacrificed,"献祭要求低于55点HP，且每局只能献祭一次。");
    require_mech(slot>0 && static_cast<std::size_t>(slot)<=p[player].heroes.size() &&
                 p[player].heroes[slot-1].alive && p[player].heroes[slot-1].egg==0,
                 "只能献祭未献祭的原始英雄。");
    const Hero hero=p[player].heroes[slot-1].hero;
    p[player].heroes[slot-1].alive=false;
    p[player].sacrificed=true;
    say(p[player].name+"献祭"+heroName(hero)+"。");
    if (hero==Hero::Warrior) p[player].warriorUntil=round+1;
    else if (hero==Hero::Priest) p[player].shield=3;
    else if (hero==Hero::Wizard) setHP(player,p[1-player].hp,"献祭巫师");
    else {
        ++p[1-player].cherry;
        p[player].blockSkill=false;
    }
    if (phase==Phase::Play) afterAction(player);
}
} // namespace kpw
