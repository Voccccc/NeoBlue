#!/usr/bin/env python3
"""Constrained, reproducible calibration of NeoBlue's historical research profiles."""

import argparse
from collections import Counter
from concurrent.futures import ThreadPoolExecutor
import gzip
import hashlib
import json
from math import log10
from pathlib import Path
import random
from statistics import mean, median
import sys

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "tests"))

TRAIN = frozenset(range(1, 5))
HOLDOUT = frozenset((5, 6))
BASE = {"Mode": "Deterministic", "Hash": 4, "OwnBook": False, "Diagnostics": True,
        "Reconstructed Host": True, "Chip Evaluation": True}
EVAL = {"King Shelter": (6, 9, 12), "King Attack": (3, 5, 7), "Rook Open File": (12, 16, 20),
        "Mobility": (1, 2, 3)}
SEARCH = {"Chip Fast Window": (0, 24, 48), "Host Reverse Quiet Order": (False, True),
          "Host Competitiveness": (24, 32, 40), "Host Credit Percent": (75, 100, 125)}
BASELINE = {"Chip Fast Window": 0, "Host Reverse Quiet Order": False, "Host Competitiveness": 32,
            "Host Credit Percent": 100, "Clock Reserve Percent": 100, "Cluster Network us": 35,
            "Cluster Poll us": 4, **{key: bounds[1] for key, bounds in EVAL.items()}}
TARGET_WEIGHTS = {"static": .24, "score": .16, "pv": .16, "leader": .09, "decision": .10,
                  "rank": .11, "work_shape": .07, "depth": .07}
PROFILE = ROOT / "data/neoblue-2.0-profiles.json"
ARCHIVE = ROOT / "data/ibm-1997-history.json.gz"


def load_support():
    global chess, analyse, pv_prefix_length, load_games, REFERENCE_CORPORA
    global paired_roots, query, fields, position_command, Uci, references, sp_run
    from accuracy_benchmark import chess, analyse, pv_prefix_length, load_games, REFERENCE_CORPORA
    from evaluation_benchmark import paired_roots, query, fields, position_command
    from match_controller_replay import Uci
    from deep_blue_traces import reference_positions
    from sp_benchmark import run as sp_run
    references = list(reference_positions(ROOT / "data/kasparov-deep-blue-1997.pgn"))


def read(path):
    data = path.read_bytes()
    return json.loads(gzip.decompress(data) if path.suffix == ".gz" else data)


def write(path, payload):
    data = (json.dumps(payload, sort_keys=True, separators=(",", ":"), allow_nan=False) + "\n").encode()
    path.write_bytes(gzip.compress(data, mtime=0) if path.suffix == ".gz" else data)


def key(position):
    return tuple(position["fen"].split()[:4])


def sampled(collection, n):
    if len(collection) <= n:
        return list(collection)
    return [collection[(2*i+1)*len(collection)//(2*n)] for i in range(n)]


def sections(archive):
    roots, exclusions = paired_roots(archive)
    # Repeated diagnostics of the same static root do not give extra weight.
    static = {}
    for row in roots:
        static.setdefault((row["game"], row["turn"], key(row)), row)
    all_games = {}
    for game, group in enumerate(archive["games"], 1):
        candidates = []
        for turn in group["turns"]:
            leaders = {}
            for event in turn["events"]:
                if (event["kind"] == "score" and event["scope"] == "played"
                        and event["phase"] == "on_clock" and not event["timeout"]
                        and not event["reused_or_provisional"] and event.get("pv_first")
                        and event["iteration"]):
                    depth = event["iteration"][0]
                    old = leaders.get(depth, {})
                    counter = event.get("work_counters", {}).get("i", {}).get("scaled")
                    leaders[depth] = {"cp": event["score"], "pv": event["pv"]["moves"],
                                      "counter_i": counter if counter else old.get("counter_i"),
                                      "line": event["line"]}
            if 3 in leaders:
                candidates.append({"game": game, "turn": turn["turn"], "played": turn["move"],
                                   "leaders": leaders, **turn["position"]})
        all_games[game] = candidates

    train_keys = {key(t["position"]) for g in TRAIN for t in archive["games"][g-1]["turns"]}
    def split(groups):
        available = {g: [r for r in all_games[g] if g in TRAIN or key(r) not in train_keys] for g in groups}
        selected = []
        for g, rows in sorted(available.items()):
            # Stratify by game and by availability of a paired work counter.
            pinned = sampled([r for r in rows if r["leaders"][3]["counter_i"]], 2)
            remaining = [r for r in rows if r not in pinned]
            chosen = sorted(pinned + sampled(remaining, max(1, 7-len(pinned))), key=lambda r:r["turn"])
            for row in chosen:
                selected.append({**row, "rank": row in sampled(chosen, 2)})
        return ([r for r in static.values() if r["game"] in groups and
                 (r["game"] in TRAIN or key(r) not in train_keys)], selected)
    return split, exclusions


def board_at(row):
    board = chess.Board(row["initial_fen"])
    for move in row["history"]:
        board.push_uci(move)
    assert board.fen() == row["fen"]
    return board


def static_eval(engine, options, rows):
    scores = []
    with Uci(engine) as proc:
        for name, value in options.items():
            proc.command(f"setoption name {name} value {str(value).lower()}")
        for row in rows:
            proc.command(position_command(row))
            current = int(fields(query(proc.proc, "eval", "eval_end")[-1])["total"])
            scores.append({"game": row["game"], "turn": row["turn"], "reference": row["ibm_fulleval"],
                           "score": current, "line": row["line"]})
    return scores


def relative_rank(engine, board, target, visits):
    outcomes = []
    moves = sorted(board.legal_moves, key=lambda move: move.uci())
    for move in moves:
        result = analyse(engine, board, depth=1, nodes=visits, game=object(), root_move=move)
        row = result["iterations"].get(1)
        if row and row["score"] is not None:
            score = row["score"]
            if "cp" in score:
                value = score["cp"]
            elif score["mate"] > 0:
                value = 32000 - score["mate"]
            else:
                value = -32000 - score["mate"]
            outcomes.append((move.uci(), value))
    target_score = next((s for m,s in outcomes if m==target), None)
    rank = None if target_score is None or len(outcomes) != len(moves) else 1+sum(s>target_score for _,s in outcomes)
    return {"rank": rank, "candidates": len(moves), "covered": len(outcomes), "scores": outcomes}


def searches(engine, options, rows, visits):
    out = []
    with chess.engine.SimpleEngine.popen_uci(str(engine.resolve()), timeout=100) as proc:
        proc.configure({**BASE, **options})
        for row in rows:
            board = board_at(row)
            result = analyse(proc, board, depth=4, nodes=visits, game=object())
            pair = {d: {"reference": row["leaders"][d], "observed": result["iterations"].get(d)}
                    for d in (3,4) if d in row["leaders"]}
            rank = relative_rank(proc, board, row["played"], visits) if row["rank"] else None
            out.append({"game": row["game"], "turn": row["turn"], "played": row["played"],
                        "selected": result["bestmove"], "pairs": pair, "rank": rank,
                        "completed": sorted(result["iterations"])})
    return out


def clipped(value):
    return min(1.,value)


def score(static, search):
    losses = {name: [] for name in TARGET_WEIGHTS}
    metrics = Counter()
    work = []
    for result in static:
        error = abs(result["score"]-result["reference"])
        losses["static"].append(clipped(error/100))
        metrics["static_n"] += 1
        metrics["static_abs_total"] += error
    for row in search:
        final = row["selected"] == row["played"]
        losses["decision"].append(int(not final))
        metrics["move_agreed"] += final
        metrics["move_n"] += 1
        for depth, pair in row["pairs"].items():
            ref, obs = pair["reference"], pair["observed"]
            losses["depth"].append(int(obs is None))
            metrics["iteration_opportunities"] += 1
            if not obs:
                # Prevent slow profiles from erasing hard comparisons by timing out.
                for name in ("score","pv","leader"):
                    losses[name].append(1.)
                continue
            metrics["iteration_pairs"] += 1
            metrics["cp_abs_total"] += abs(obs["score"]["cp"]-ref["cp"]) if "cp" in obs["score"] else 150
            losses["score"].append(clipped((abs(obs["score"]["cp"]-ref["cp"]) if "cp" in obs["score"] else 150)/150))
            prefix = pv_prefix_length(obs["pv"], ref["pv"])
            compare = min(len(ref["pv"]), 4)
            losses["pv"].append(1-prefix/compare if prefix<compare else 0.)
            metrics["pv_plies"] += min(prefix,compare)
            metrics["pv_possible"] += compare
            agreed = obs["move"]==ref["pv"][0]
            metrics["leader_agreed"] += agreed
            losses["leader"].append(int(not agreed))
            if ref["counter_i"] and obs["nodes"]:
                work.append((depth, log10(ref["counter_i"]), log10(obs["nodes"])))
        if row["rank"] is not None:
            rank = row["rank"]["rank"]
            metrics["rank_n"] += 1
            if rank:
                metrics["top_3"] += rank<=3
                metrics["rank_complete"] += 1
                metrics["reciprocal_rank_sum"] += 1/rank
            losses["rank"].append(1-1/rank if rank else 1.)
    # Compare only shape after removing the per-iteration scale. Archive 'i'
    # counters are an exploratory work proxy with unknown scope and rounding.
    for depth in {entry[0] for entry in work}:
        batch = [(ref,obs) for d,ref,obs in work if d==depth]
        if len(batch)<2:
            continue
        shift = median([obs-ref for ref,obs in batch])
        losses["work_shape"].extend(clipped(abs(obs-ref-shift)) for ref,obs in batch)
    metrics["work_pairs"] = len(losses["work_shape"])
    components = {name: mean(values) for name,values in losses.items() if values}
    weight = sum(TARGET_WEIGHTS[key] for key in components)
    objective = sum(TARGET_WEIGHTS[key]*value for key,value in components.items())/weight if weight else None
    return {"objective": objective, "components": components, "raw": dict(metrics)}


def deviations(options):
    return {k:v for k,v in options.items() if k not in BASELINE or BASELINE[k]!=v}


def loss(record):
    return record["summary"]["objective"]+0.005*len(deviations(record["options"]))


def profile_record(engine, options, dataset, visits, static=None):
    stats, rows = dataset
    static = static_eval(engine, options, stats) if static is None else static
    dynamic = searches(engine, options, rows, visits)
    return {"options": options, "static": static, "search": dynamic, "summary": score(static,dynamic)}


def parallel(jobs, callback, choices):
    with ThreadPoolExecutor(max_workers=jobs) as pool:
        for record in pool.map(callback, choices):
            yield record


def grouped_bootstrap(before, after):
    rng=random.Random(1997)
    batches=[]
    for game in sorted(TRAIN):
        a,b=({"summary": score([r for r in profile["static"] if r["game"]==game],
                                [r for r in profile["search"] if r["game"]==game])}
             for profile in (before,after))
        batches.append(b["summary"]["objective"]-a["summary"]["objective"])
    means=sorted(mean(rng.choices(batches,k=len(batches))) for _ in range(2000))
    return {"game_deltas":batches, "interval":[means[49],means[1949]], "sample_unit":"game",
            "note":"Descriptive paired resampling, conditional on the selected profiles."}


def clock_sweep(archive):
    from statistics import mean
    def rows(games):
        for game in games:
            for prior, current in zip(game["turns"],game["turns"][1:]):
                alarm = next((e for e in current["events"] if e["kind"]=="normal_alarm" and e["phase"]=="on_clock"), None)
                if not alarm or not prior["moves_to_control"] or current["turn"]>60:
                    continue
                phase=sum(current["turn"]>end for end in (13,20,40))
                yield (prior["remaining_seconds"],prior["moves_to_control"],alarm["calculated_seconds"],phase)
    def fit(values, percent):
        return mean(abs((time-min(time/2,(900,1050,1500,1650)[phase]*percent/100))/moves-target)
                    for time,moves,target,phase in values)
    train=list(rows(archive["games"][:4]))
    held=list(rows(archive["games"][4:]))
    grid=[{"percent":p,"train_mae_seconds":fit(train,p)} for p in range(80,121,5)]
    chosen=min(grid,key=lambda r:(r["train_mae_seconds"]+.10*abs(r["percent"]-100),abs(r["percent"]-100)))
    return {"grid": grid, "train_n":len(train), "heldout_n":len(held), "selected":chosen["percent"],
            "heldout_mae_seconds":{"baseline":fit(held,100),"selected":fit(held,chosen["percent"])}}


def technical_run(engine, options, fixture, visits):
    (game,turn,side),board,played=fixture
    with chess.engine.SimpleEngine.popen_uci(str(engine.resolve()), timeout=120) as proc:
        proc.configure({**BASE,**options})
        result=analyse(proc,board,depth=6,nodes=visits,game=object())
    r=result["iterations"].get(6)
    main=r["host_trace"]["main_combined"] if r else None
    host=r["trace"]["max_host_ply"] if r else None
    error=abs(host-5)+max(0,11-main,main-21) if r else None
    return {"game":game,"turn":turn,"played":played.uci(),"options":options,"visits_cap":visits,
            "last_iteration":max(result["iterations"],default=0),"depth6_gap":error,
            "ibm_junior_depth6":{"host":5,"combined":[11,21]},"result":result}


def technical(engine, candidate, visits, holdout_visits, jobs):
    # One forcing position during sensitivity analysis. The quiet Game 5
    # fixture is evaluated only after selection and uses the same measurement.
    base=candidate.copy()
    sweeps = ([{}] if base else []) + [base, {**base,"Host Competitiveness":24}, {**base,"Host Competitiveness":40},
              {**base,"Host Credit Percent":75},{**base,"Host Credit Percent":125},
              {**base,"Host Reverse Quiet Order":True}]
    train=list(parallel(jobs,lambda opts:technical_run(engine,opts,references[0],visits),sweeps))
    held=list(parallel(jobs,lambda opts:technical_run(engine,opts,references[1],holdout_visits),[{},base]))
    return {"train_sensitivity":train,"heldout":held,"release_host_parameters":"prior retained"}


def schedule_sweep(engine, candidate):
    quiet=chess.Board("6k1/5ppp/8/1p6/1P6/8/5PPP/6K1 w - - 0 1")
    forcing=chess.Board("4k3/4r3/3b4/8/8/3B4/4R3/4K3 w - - 0 1")
    output=[]
    for network,poll in ((20,4),(35,4),(70,4),(35,2),(35,8)):
        for name,board in (("quiet",quiet),("forcing",forcing)):
            result=sp_run(engine,board,"cluster",3,65000,
                          extra={**candidate,"Cluster Warmup":0,
                                 "Cluster Network us":network,"Cluster Poll us":poll})
            output.append({"fixture":name,"network_us":network,"poll_us":poll,
                           "move":result["move"],"simulation":result["simulation"]})
    return {"sweeps":output,"selection":"prior retained",
            "reason":"Only aggregate speedup and utilization survived. No matching event trace is available."}


def independent(engine, options, target_keys, visits):
    results = {}
    with chess.engine.SimpleEngine.popen_uci(str(engine.resolve()), timeout=100) as proc:
        proc.configure({**BASE,**options})
        for label,(filename,games,count) in REFERENCE_CORPORA.items():
            observations=[]
            for group in load_games(ROOT/"data"/filename,games,count):
                eligible=[p for p in group if tuple(p.board.fen().split()[:4]) not in target_keys]
                for pos in sampled(eligible,5):
                    prediction=analyse(proc,pos.board,depth=3,nodes=visits,game=object())
                    observations.append({"game":pos.game,"turn":pos.board.fullmove_number,
                                         "fen":pos.board.fen(),"played":pos.recorded.uci(),
                                         "selected":prediction["bestmove"],"depth3":3 in prediction["iterations"]})
            results[label]={"count":len(observations),"depth3":sum(r["depth3"] for r in observations),
                            "agreed":sum(r["played"]==r["selected"] for r in observations),"rows":observations}
    return results


def calibrate(args):
    load_support()
    archive=read(ARCHIVE)
    split,excluded=sections(archive)
    train=split(TRAIN)
    origin=[{}]+[{name:value} for name,values in EVAL.items() for value in (values[0],values[-1])]
    def screen(opts):
        result=static_eval(args.engine,opts,train[0])
        return {"options":opts,"static":result,"loss":score(result,[])["components"]["static"]}
    screens=list(parallel(args.jobs,screen,origin))
    top=sorted(screens[1:],key=lambda r:(r["loss"],str(r["options"])))
    combined=next(({**top[0]["options"],**other["options"]} for other in top[1:]
                   if top[0]["options"].keys()!=other["options"].keys()),{})
    combined_record=screen(combined)
    screens.append(combined_record)
    selected_static=[screens[0],*top[:3],combined_record]
    # Evaluate the documented filtering concept under two approximate thresholds,
    # plus interaction with the strongest static change and one ordering ablation.
    candidates=[(r["options"],r["static"]) for r in selected_static]
    candidates += [({"Chip Fast Window":v},screens[0]["static"]) for v in SEARCH["Chip Fast Window"][1:]]
    candidates += [({**top[0]["options"],"Chip Fast Window":24},top[0]["static"]),
                   ({"Host Reverse Quiet Order":True},screens[0]["static"])]
    records=[]
    def measured(candidate):
        return profile_record(args.engine,candidate[0],train,args.visits,candidate[1])
    for record in parallel(args.jobs,measured,candidates):
        records.append(record)
        print("training",record["options"],round(loss(record),5),flush=True)
    ordered=sorted(records,key=lambda r:(loss(r),len(deviations(r["options"])),str(r["options"])))
    baseline=records[0]
    # Require at least a one percentage-point training advantage after penalty.
    frozen=ordered[0] if loss(baseline)-loss(ordered[0])>=.01 else baseline
    alternative=next(r for r in ordered if r["options"]!=frozen["options"])
    frozen_options={"baseline":{}, "selected":frozen["options"], "alternative":alternative["options"]}
    print("frozen before held-out",frozen_options,flush=True)
    held=split(HOLDOUT)
    held_reports=dict(zip(frozen_options,parallel(args.jobs,
        lambda opts:profile_record(args.engine,opts,held,args.visits),frozen_options.values())))
    print("held-out",{label:r["summary"]["objective"] for label,r in held_reports.items()},flush=True)
    controls=clock_sweep(archive)
    all_target_keys={key(t["position"]) for g in archive["games"] for t in g["turns"]}
    independent_reports=dict(zip(("baseline","selected","alternative"),parallel(args.jobs,
        lambda opts:independent(args.engine,opts,all_target_keys,args.visits),frozen_options.values())))
    report={
        "schema":1,"engine_sha256":hashlib.sha256(args.engine.read_bytes()).hexdigest(),
        "archive_sha256":hashlib.sha256(ARCHIVE.read_bytes()).hexdigest(),
        "settings":{"train_games":sorted(TRAIN),"heldout_games":sorted(HOLDOUT),
                    "visits":args.visits,"deep_visits":args.deep_visits,"holdout_deep_visits":args.holdout_deep_visits,
                    "objective_weights":TARGET_WEIGHTS,
                    "minimum_training_gain":.01,"per_parameter_penalty":.005,"frozen_baselines":BASELINE},
        "excluded_static":excluded,"selection":frozen_options,"clock":controls,"static_screen":screens,
        "training":records,"heldout":held_reports,"bootstrap":grouped_bootstrap(baseline,frozen),
        "independent":independent_reports,"deployment_gate": {
            "max_heldout_regression":.01,
            "pass": held_reports["selected"]["summary"]["objective"] <= held_reports["baseline"]["summary"]["objective"]+.01},
    }
    write(args.output,report)
    if args.deep_visits:
        report["technical"]=technical(args.engine,frozen["options"],args.deep_visits,args.holdout_deep_visits,args.jobs)
        write(args.output,report)
    report["scheduling"]=schedule_sweep(args.engine,frozen["options"])
    write(args.output,report)
    print("report",args.output,"gate",report["deployment_gate"],flush=True)


def replay_holdout(args):
    load_support()
    archive=read(ARCHIVE)
    fitted=read(args.fit_report)
    if hashlib.sha256(ARCHIVE.read_bytes()).hexdigest()!=fitted["archive_sha256"]:
        raise SystemExit("The fitted report uses a different archive.")
    heldout=set(fitted["settings"]["heldout_games"])
    boards=load_games(ROOT/"data/kasparov-deep-blue-1997.pgn",6,260)
    leaders={}
    for game, group in enumerate(archive["games"],1):
        if game not in heldout:
            continue
        for row in group["turns"]:
            for event in row["events"]:
                if (event["kind"]=="score" and event.get("phase")=="on_clock"
                    and event.get("scope")=="played" and not event["timeout"]
                    and not event["reused_or_provisional"] and event.get("pv_first")
                    and event["iteration"] and event["iteration"][0]==args.depth):
                    leaders[(game,row["turn"])]=event
    def profile(options):
        rows=[]
        with chess.engine.SimpleEngine.popen_uci(str(args.engine.resolve()),timeout=100) as proc:
            proc.configure({**BASE,**options})
            for game in sorted(heldout):
                for position in boards[game-1]:
                    board=position.board
                    ref=leaders.get((game,board.fullmove_number))
                    result=analyse(proc,board,depth=args.depth,nodes=args.visits,game=object())
                    completed=result["iterations"].get(args.depth)
                    rows.append({"game":game,"turn":board.fullmove_number,"played":position.recorded.uci(),
                                 "selected":result["bestmove"],"completed":completed,
                                 "logged_leader":ref["pv_first"] if ref else None,
                                 "pv_prefix":pv_prefix_length(completed["pv"],ref["pv"]["moves"])
                                     if completed and ref else None})
        return {"positions":rows,"complete":sum(bool(r["completed"]) for r in rows),
                "final_agreement":sum(r["played"]==r["selected"] for r in rows),
                "paired_leaders":sum(r["pv_prefix"] is not None for r in rows),
                "leader_agreement":sum(r["pv_prefix"] is not None and r["pv_prefix"]>0 for r in rows)}
    selections=fitted["selection"]
    output=dict(zip(selections,parallel(args.jobs,profile,selections.values())))
    write(args.output,{"engine_sha256":hashlib.sha256(args.engine.read_bytes()).hexdigest(),
                       "depth":args.depth,"visits":args.visits,"cohort":sorted(heldout),"results":output})
    for name,values in output.items():
        print(name,{k:v for k,v in values.items() if k!="positions"})

def print_profile(args):
    profiles=read(args.file or PROFILE)
    aliases=profiles.get("aliases",{})
    key=aliases.get(args.name, args.name)
    # The legacy file retains its original calibration parameters for explicit replays.
    if args.file is None and key in ("closest-parity", "most-faithful"):
        print("setoption name Profile value " + key.replace("-", " ").title())
        return
    config=profiles["profiles"].get(key)
    if config is None:
        raise SystemExit(f"Unknown profile: {args.name}. Available: {', '.join(profiles['profiles'])}")
    for name,value in config["options"].items():
        literal=str(value).lower() if isinstance(value,bool) else str(value)
        print(f"setoption name {name} value {literal}")


def main():
    parser=argparse.ArgumentParser(description=__doc__)
    commands=parser.add_subparsers(dest="command",required=True)
    run=commands.add_parser("calibrate",help="run bounded sweeps, holdout evaluation and independent tests")
    run.add_argument("engine",type=Path)
    run.add_argument("--output",type=Path,required=True)
    run.add_argument("--visits",type=int,default=80000)
    run.add_argument("--deep-visits",type=int,default=1600000)
    run.add_argument("--holdout-deep-visits",type=int,default=5500000)
    run.add_argument("--jobs",type=int,default=2)
    validate=commands.add_parser("validate",help="replay every move in the frozen holdout cohort")
    validate.add_argument("engine",type=Path)
    validate.add_argument("--fit-report",type=Path,required=True)
    validate.add_argument("--output",type=Path,required=True)
    validate.add_argument("--depth",type=int,default=3)
    validate.add_argument("--visits",type=int,default=80000)
    validate.add_argument("--jobs",type=int,default=2)
    profile=commands.add_parser("profile",help="emit UCI commands for a saved profile")
    profile.add_argument("name")
    profile.add_argument("--file",type=Path,help="use an explicit archived profile file")
    args=parser.parse_args()
    if args.command=="profile":
        print_profile(args)
    elif args.command=="validate":
        if min(args.jobs,args.visits,args.depth)<=0:
            parser.error("invalid visit, depth or worker limit")
        replay_holdout(args)
    else:
        if min(args.jobs,args.visits)<=0 or args.deep_visits<0 or args.holdout_deep_visits<1:
            parser.error("invalid visit or worker limits")
        calibrate(args)


if __name__=="__main__":
    main()
