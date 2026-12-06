#include "sp_sim.h"

#include <algorithm>
#include <ostream>
#include <queue>

namespace nb::sp {

Machine::Machine(Config settings) : config(settings), state(settings.seed ? settings.seed : 1) {
    config.nodes=std::clamp(config.nodes,1,MatchNodes);
    config.chips=std::clamp(config.chips,1,32);
    config.poll=std::max<Tick>(1,config.poll);
    config.quietRate=std::max<uint64_t>(1,config.quietRate);
    config.forcingRate=std::max<uint64_t>(1,config.forcingRate);
    config.jitter=std::clamp(config.jitter,0,100);
    nodes.resize(config.nodes);
}

Tick Machine::noise(Tick time) {
    if (config.policy!=Policy::Async || !config.jitter) return time;
    state^=state<<13;
    state^=state>>7;
    state^=state<<17;
    return time+(time*(state%uint64_t(config.jitter+1)))/100;
}

void Machine::event(Tick at,uint64_t type,uint64_t node,uint64_t job) {
    ++telemetry.events;
    for (auto part : {at,type,node,job})
        telemetry.digest=(telemetry.digest^part)*1099511628211ULL;
}

Tick Machine::packet(Tick time,bool fromMaster) {
    ++telemetry.packets;
    if (fromMaster) {
        masterWire=std::max(time,masterWire)+config.control;
        time=masterWire;
    }
    return time+noise(config.network);
}

void Machine::visit(int node,uint64_t count) {
    const Tick time=count*config.hostVisit;
    nodes[node].host+=time;
    nodes[node].clock+=time;
}

void Machine::upload(int node) {
    auto& sp=nodes[node];
    if (sp.uploaded) return;
    ++sp.uploaded;
    sp.clock+=config.upload;
    sp.busTime+=config.upload;
    event(sp.clock,1,node,0);
}

Tick Machine::duration(const ChipWork& work) const {
    const auto hot=std::min(work.positions,4*work.forcing+work.slow/8+
                            (work.tactical?work.positions/4:0));
    const auto ns=[](uint64_t visits,uint64_t rate) {
        return (visits*1000000000ULL+rate-1)/rate;
    };
    return ns(work.positions-hot,config.quietRate)+ns(hot,config.forcingRate);
}

ChipSlot Machine::submitChip(int node,const ChipWork& work,uint32_t reserved) {
    upload(node);
    auto& sp=nodes[node];
    const auto due=[&](int i) {
        return std::max({sp.clock,sp.chips[i].available,sp.cards[i/ChipsPerCard]});
    };
    int lane=-1;
    for (int i=0;i<config.chips;++i) {
        if (reserved & (uint32_t(1)<<i)) continue;
        if (lane<0 || due(i)<due(lane) || (due(i)==due(lane) && sp.chips[i].issued<sp.chips[lane].issued))
            lane=i;
    }
    const Tick transfer=noise(config.bus);
    auto& card=sp.cards[lane/ChipsPerCard];
    auto& chip=sp.chips[lane];
    card=std::max(sp.clock,card)+transfer;
    const Tick begin=std::max(card,chip.available);
    const Tick finish=begin+noise(duration(work));
    const Tick ready=((finish+config.poll-1)/config.poll)*config.poll;
    chip.available=ready;
    ++chip.issued;
    ++telemetry.chipJobs;
    chip.queue+=begin-sp.clock;
    sp.busTime+=transfer;
    event(begin,2,node,lane);
    return {lane,begin,finish,ready};
}

Tick Machine::readChip(int node,const ChipSlot& slot) {
    auto& sp=nodes[node];
    auto& card=sp.cards[slot.lane/ChipsPerCard];
    const Tick transfer=noise(config.bus);
    card=std::max({sp.clock,slot.ready,card})+transfer;
    sp.busTime+=transfer;
    return card;
}

void Machine::settle(int node,const ChipSlot& slot,const ChipWork& work,Tick time,bool cancelled) {
    auto& chip=nodes[node].chips[slot.lane];
    const Tick finish=std::min(slot.finish,time);
    const Tick elapsed=finish>slot.begin?finish-slot.begin:0;
    chip.busy+=elapsed;
    if (cancelled) {
        ++chip.cancelled;
        ++telemetry.chipCancelled;
        chip.available=std::min(chip.available,time);
    } else if (work.status==Status::Done) {
        ++chip.completed;
        ++telemetry.chipCompleted;
    } else {
        ++chip.aborted;
        ++telemetry.chipAborted;
        if (work.status==Status::Redistribute) ++telemetry.chipReturns;
    }
    const Tick span=slot.finish-slot.begin;
    const auto positions=cancelled && span ? work.positions*elapsed/span : work.positions;
    chip.positions+=positions;
    telemetry.chipPositions+=positions;
    event(time,cancelled?4:3,node,slot.lane);
}

void Machine::one(int node,const ChipWork& work) {
    const auto slot=submitChip(node,work);
    auto& sp=nodes[node];
    const Tick end=readChip(node,slot);
    sp.wait+=end-sp.clock;
    sp.polls+=std::max<Tick>(1,(end-sp.clock)/config.poll);
    sp.clock=end;
    settle(node,slot,work,end,false);
    telemetry.peakChipBatch=std::max(telemetry.peakChipBatch,1);
}

void Machine::chips(int node,const std::vector<ChipWork>& work,const Poll& poll) {
    for (size_t start=0;start<work.size();start+=config.chips) {
        const size_t length=std::min<size_t>(config.chips,work.size()-start);
        auto& sp=nodes[node];
        upload(node);
        const Tick startTime=sp.clock;
        std::vector<std::pair<ChipSlot,size_t>> queue;
        uint32_t reserved=0;
        for (size_t i=start;i<start+length;++i) {
            const auto slot=submitChip(node,work[i],reserved);
            reserved|=uint32_t(1)<<slot.lane;
            queue.push_back({slot,i});
        }
        telemetry.peakChipBatch=std::max(telemetry.peakChipBatch,int(length));
        std::stable_sort(queue.begin(),queue.end(),[](const auto& a,const auto& b) {
            return a.first.ready<b.first.ready;
        });
        bool proceed=true;
        for (const auto& job : queue) {
            const auto& slot=job.first;
            if (proceed) {
                sp.clock=readChip(node,slot);
                settle(node,slot,work[job.second],sp.clock,false);
                proceed=poll(job.second);
            } else {
                const Tick transfer=noise(config.bus);
                auto& card=sp.cards[slot.lane/ChipsPerCard];
                const Tick end=std::max(sp.clock,card)+transfer;
                sp.busTime+=transfer;
                card=end;
                settle(node,slot,work[job.second],end,true);
                sp.clock=end;
            }
        }
        sp.wait+=sp.clock-startTime;
        sp.polls+=std::max<Tick>(1,(sp.clock-startTime)/config.poll);
        if (!proceed) break;
    }
}

void Machine::split(Split kind,size_t jobs,int initialBound,const Run& run,const Deliver& deliver,
                    const std::vector<Job>* types) {
    if (!jobs || !canSplit() || (types && types->size()!=jobs)) return;
    activeSplit=true;
    switch (kind) {
    case Split::Root: ++telemetry.root; break;
    case Split::Principal: ++telemetry.principal; break;
    case Split::Cut: ++telemetry.cut; break;
    case Split::All: ++telemetry.all; break;
    case Split::PrincipalEvidence: ++telemetry.principalEvidence; break;
    case Split::FirstCut: ++telemetry.firstCut; break;
    case Split::LateCut: ++telemetry.lateCut; break;
    }
    if (types) {
        const bool offsets=std::any_of(types->begin(),types->end(),[](Job job) {
            return job==Job::FullOffset || job==Job::ReducedOffset;
        });
        const bool threats=std::any_of(types->begin(),types->end(),[](Job job) {
            return job==Job::MaterialThreat || job==Job::MateThreat;
        });
        if (offsets && threats) ++telemetry.mixedEvidence;
    }
    const auto jobType=[&](size_t index) { return types?(*types)[index]:Job::Search; };
    enum {Start,Finish,Return,Bound};
    struct Message {
        Tick at;
        size_t index,order;
        int node,type,bound;
        TaskResult result;
        bool operator<(const Message& other) const {
            return at==other.at ? order>other.order : at>other.at;
        }
    };
    struct Worker { bool busy=false; std::optional<Message> deck; };
    std::vector<Worker> workers(nodes.size());
    std::priority_queue<Message> queue;
    size_t next=0,order=0;
    int bound=initialBound;
    bool proceed=true;
    auto assign=[&](int node) {
        auto& w=workers[node];
        if (next==jobs || w.deck) return;
        Message msg{packet(now(),true),next++,order++,node,Start,bound,{}};
        if (w.busy) {
            w.deck=msg;
            ++nodes[node].onDeck;
        } else {
            w.busy=true;
            queue.push(msg);
        }
    };
    for (int i=1;i<config.nodes;++i) {
        nodes[i].bound=initialBound;
        assign(i);
    }
    for (int i=1;i<config.nodes;++i) assign(i);
    while (!queue.empty()) {
        auto message=queue.top();
        queue.pop();
        auto& node=nodes[message.node];
        auto& worker=workers[message.node];
        if (!proceed) {
            if (message.type==Start) { ++telemetry.taskCancelled; ++node.cancelled; }
            if (message.type==Finish || message.type==Return) { ++telemetry.busyDiscarded; ++node.discarded; }
            continue;
        }
        event(message.at,10+message.type,message.node,message.index);
        if (message.type==Start) {
            node.clock=std::max(node.clock,message.at)+config.control;
            ++node.jobs;
            ++telemetry.started[size_t(jobType(message.index))];
            node.bound=std::max(node.bound,message.bound);
            message.result=run(message.index,message.node,node.bound);
            message.at=node.clock;
            message.order=order++;
            message.type=Finish;
            queue.push(message);
        } else if (message.type==Finish) {
            if (worker.deck) {
                auto start=*worker.deck;
                start.at=std::max(start.at,message.at);
                queue.push(start);
                worker.deck.reset();
            } else {
                worker.busy=false;
            }
            message.at=packet(message.at,false);
            message.order=order++;
            message.type=Return;
            queue.push(message);
        } else if (message.type==Return) {
            nodes[0].clock=std::max(now(),message.at)+config.control;
            ++node.returned;
            if (message.result.status==Status::Done) ++telemetry.completed[size_t(jobType(message.index))];
            if (message.result.status==Status::Redistribute) {
                ++node.aborted;
                ++telemetry.redistributions;
            }
            node.ttEntries+=message.result.ttEntries;
            telemetry.ttEntries+=message.result.ttEntries;
            const auto decision=deliver(message.index,message.node,message.result);
            proceed=decision.proceed;
            if (proceed && decision.bound && *decision.bound>bound) {
                bound=*decision.bound;
                ++telemetry.boundUpdates;
                for (int i=1;i<config.nodes;++i)
                    if (workers[i].busy)
                        queue.push({packet(now(),true),0,order++,i,Bound,bound,{}});
            }
            if (proceed) assign(message.node);
        } else {
            node.bound=std::max(node.bound,message.bound);
        }
    }
    if (!proceed) {
        telemetry.taskCancelled+=jobs-next;
        for (int i=1;i<config.nodes;++i) {
            if (workers[i].deck) { ++telemetry.taskCancelled; ++nodes[i].cancelled; }
            if (workers[i].busy) {
                const Tick arrival=packet(now(),true);
                nodes[0].clock=std::max(now(),packet(std::max(arrival,nodes[i].clock),false))+config.control;
            }
        }
    }
    activeSplit=false;
}

void Machine::report(std::ostream& out,int iteration,bool detail) const {
    const auto& s=telemetry;
    out<<"info string sp_summary iteration="<<iteration<<" virtual_ns="<<now()
       <<" events="<<s.events<<" digest="<<s.digest<<" nodes="<<config.nodes<<" chips="<<config.nodes*config.chips
       <<" root_splits="<<s.root<<" pv_splits="<<s.principal<<" cut_splits="<<s.cut<<" all_splits="<<s.all
       <<" packets="<<s.packets<<" bound_updates="<<s.boundUpdates<<" unstarted_tasks_cancelled="<<s.taskCancelled
       <<" obsolete_worker_results="<<s.busyDiscarded<<" worker_returns="<<s.redistributions
       <<" tt_entries="<<s.ttEntries<<" chip_jobs="<<s.chipJobs<<" chip_completed="<<s.chipCompleted
       <<" chip_cancelled="<<s.chipCancelled<<" chip_aborted="<<s.chipAborted
       <<" chip_returns="<<s.chipReturns<<" chip_positions="<<s.chipPositions<<" peak_chip_batch="<<s.peakChipBatch
       <<" pv_evidence_batches="<<s.principalEvidence<<" first_fail_high_batches="<<s.firstCut
       <<" late_fail_high_batches="<<s.lateCut<<" mixed_evidence_batches="<<s.mixedEvidence
       <<" pv_boundary_windows="<<s.boundaryWindows;
    constexpr const char* labels[]{"search","full_offset","reduced_offset","material_threat","mate_threat"};
    for (size_t i=0;i<JobCount;++i)
        out<<' '<<labels[i]<<"_jobs="<<s.started[i]<<' '<<labels[i]<<"_completed="<<s.completed[i];
    out<<'\n';
    if (!detail) return;
    for (int i=0;i<config.nodes;++i) {
        const auto& n=nodes[i];
        out<<"info string sp_node id="<<i<<" clock_ns="<<n.clock<<" host_ns="<<n.host
           <<" wait_ns="<<n.wait<<" bus_ns="<<n.busTime<<" jobs="<<n.jobs<<" returns="<<n.returned
           <<" uploads="<<n.uploaded<<" on_deck="<<n.onDeck<<" polls="<<n.polls<<" aborted="<<n.aborted
           <<" cancelled="<<n.cancelled<<" discarded="<<n.discarded<<" tt_entries="<<n.ttEntries<<'\n';
        for (int j=0;j<config.chips;++j) {
            const auto& chip=n.chips[j];
            out<<"info string sp_chip node="<<i<<" lane="<<j<<" card="<<j/ChipsPerCard
               <<" issued="<<chip.issued<<" completed="<<chip.completed<<" cancelled="<<chip.cancelled
               <<" aborted="<<chip.aborted<<" positions="<<chip.positions<<" busy_ns="<<chip.busy
               <<" queue_ns="<<chip.queue<<'\n';
        }
    }
}

bool selfTest() {
    Config config;
    config.policy=Policy::Deterministic;
    ChipWork quiet{8000}, forcing{8000,8000,8000,true};
    Machine sequential(config), parallel(config);
    for (int i=0;i<16;++i) sequential.one(0,quiet);
    parallel.chips(0,std::vector<ChipWork>(16,quiet),[](size_t){return true;});
    if (parallel.now()>=sequential.now() || parallel.stats().peakChipBatch!=16 ||
        parallel.stats().chipPositions!=128000 || parallel.duration(forcing)<=parallel.duration(quiet)) return false;
    parallel.chips(0,{quiet,forcing},[](size_t){return false;});
    if (parallel.stats().chipCancelled!=1) return false;
    auto test=[&](Config setup) {
        Machine machine(setup);
        machine.split(Split::Root,75,0,[&](size_t job,int node,int) {
            machine.visit(node,job%11+1);
            machine.one(node,quiet);
            return job==2?TaskResult{Status::Redistribute,0}:TaskResult{Status::Done,1};
        },[](size_t job,int,TaskResult){return Decision{true,int(job+1)};});
        return machine;
    };
    auto m=test(config);
    if (m.stats().root!=1 || m.stats().redistributions!=1 || m.stats().ttEntries!=74 ||
        m.stats().boundUpdates==0 || !m.nodeStats()[1].onDeck || !m.canSplit()) return false;
    m.split(Split::Cut,120,0,[&](size_t,int node,int){m.visit(node,1);return TaskResult{};},
            [](size_t,int,TaskResult){return Decision{false,{}};});
    if (!m.stats().taskCancelled || !m.stats().busyDiscarded) return false;
    const std::vector<Job> evidence{Job::FullOffset,Job::MaterialThreat,Job::MateThreat};
    m.split(Split::PrincipalEvidence,evidence.size(),0,[&](size_t index,int node,int) {
        m.one(node,quiet);
        return TaskResult{index==2?Status::Inconclusive:Status::Done,0};
    },[](size_t,int,TaskResult){return Decision{};},&evidence);
    if (m.stats().principalEvidence!=1 || m.stats().mixedEvidence!=1 ||
        m.stats().started[size_t(Job::MateThreat)]!=1 || m.stats().completed[size_t(Job::MateThreat)]!=0 ||
        m.stats().completed[size_t(Job::FullOffset)]!=1 ||
        m.stats().completed[size_t(Job::MaterialThreat)]!=1) return false;
    config.policy=Policy::Async;
    const auto a=test(config).stats().digest;
    if (a!=test(config).stats().digest) return false;
    ++config.seed;
    return a!=test(config).stats().digest;
}

} // namespace nb::sp
