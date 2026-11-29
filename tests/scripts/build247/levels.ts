// Changing the level: !map, !levels, !yes, !no, !vote.
//
// With one player on the server the level changes at once. With more, the
// player who asked starts a vote: the level changes when more than half of the
// players say yes within VOTE_SECONDS. The one who asked counts as a yes.
//
// The change itself is the console command "changelevel" (see changeTo),
// run as the host: the host sends it to every player and all of them load the
// level at the same moment, so the game stays in sync. ("map" would also take
// map files, but it is not available with shareware data.)
import { run, sendMessage, session, log } from 'nnb';
import fs from 'fs';
import { players, playerName, isPlaying } from './players.ts';

const VOTE_SECONDS = 30;
const FAILED_VOTE_COOLDOWN_MS = 30000;

interface Level {
  episode: number;
  level: number;
  title: string;
}

// The titles of the levels a server is likely to offer. A level not listed
// here is shown by its number only.
const TITLES = new Map<string, string>([
  ['E1L1', 'Hollywood Holocaust'], ['E1L2', 'Red Light District'], ['E1L3', 'Death Row'],
  ['E1L4', 'Toxic Dump'], ['E1L5', 'The Abyss'], ['E1L6', 'Launch Facility'], ['E1L7', 'Faces of Death'],
  ['E2L1', 'Spaceport'], ['E2L2', 'Incubator'], ['E2L3', 'Warp Factor'], ['E2L4', 'Fusion Station'],
  ['E2L5', 'Occupied Territory'], ['E2L6', 'Tiberius Station'], ['E2L7', 'Lunar Reactor'],
  ['E2L8', 'Dark Side'], ['E2L9', 'Overlord'], ['E2L10', 'Spin Cycle'], ['E2L11', 'Lunatic Fringe'],
  ['E3L1', 'Raw Meat'], ['E3L2', 'Bank Roll'], ['E3L3', 'Flood Zone'], ['E3L4', 'L.A. Rumble'],
  ['E3L5', 'Movie Set'], ['E3L6', 'Rabid Transit'], ['E3L7', 'Fahrenheit'], ['E3L8', 'Hotel Hell'],
  ['E3L9', 'Stadium'], ['E3L10', 'Tier Drops'], ['E3L11', 'Freeway'],
]);

function key(episode: number, level: number): string {
  return 'E' + episode + 'L' + level;
}

function describe(l: Level): string {
  return key(l.episode, l.level) + (l.title ? ' ' + l.title : '');
}

// The levels players may pick: those of the server's map rotation
// (maplist.txt in the folder the server runs from, one level per line such as
// E1L3), or the six levels of the shareware episode when there is no list.
function offeredLevels(): Level[] {
  const out: Level[] = [];
  let lines: string[] = [];
  try {
    lines = String(fs.readFileSync('maplist.txt', 'utf8')).split('\n');
  } catch (err) {
    lines = ['E1L1', 'E1L2', 'E1L3', 'E1L4', 'E1L5', 'E1L6'];
  }
  const pattern = new RegExp('^E(\\d+)L(\\d+)$', 'i');
  for (const raw of lines) {
    const m = pattern.exec(raw.trim());
    if (!m) continue;
    const episode = parseInt(m[1], 10);
    const level = parseInt(m[2], 10);
    out.push({ episode: episode, level: level, title: TITLES.get(key(episode, level)) || '' });
  }
  return out;
}

// What a player may type after !map: a number from the list ("3"), a level
// ("E1L3", "e1l3") or part of a title ("red light", "abyss").
function findLevel(text: string): Level | undefined {
  const wanted = text.trim().toLowerCase();
  if (wanted.length === 0) return undefined;
  const levels = offeredLevels();

  if (new RegExp('^\\d+$').test(wanted)) {
    const n = parseInt(wanted, 10);
    if (n >= 1 && n <= levels.length) return levels[n - 1];
    return undefined;
  }
  for (const l of levels) {
    if (key(l.episode, l.level).toLowerCase() === wanted) return l;
  }
  for (const l of levels) {
    if (l.title && l.title.toLowerCase().indexOf(wanted) >= 0) return l;
  }
  return undefined;
}

function changeTo(l: Level): void {
  log('levels: changing to ' + describe(l));
  // With shareware data (one episode) the command takes the level number
  // only; with the full game it takes the episode and the level. A script
  // cannot tell which data the server has, so it sends both forms: the game
  // carries out the one that fits and only prints its usage for the other.
  if (l.episode === 1) run('changelevel ' + l.level);
  run('changelevel ' + l.episode + ' ' + l.level);
}

// ---- the vote --------------------------------------------------------------

interface Vote {
  level: Level;
  by: number;
  yes: Set<number>;
  no: Set<number>;
  timer: number;
}

let vote: Vote | undefined = undefined;
const lastFailed = new Map<number, number>();

function needed(): number {
  return Math.floor(players().length / 2) + 1;
}

function endVote(passed: boolean, why: string): void {
  if (!vote) return;
  const v = vote;
  vote = undefined;
  clearTimeout(v.timer);
  if (passed) {
    sendMessage('Vote passed: changing to ' + describe(v.level) + '.');
    changeTo(v.level);
  } else {
    lastFailed.set(v.by, Date.now());
    sendMessage('Vote failed (' + why + '). The level stays.');
  }
}

// Counts the votes again, as players come and go.
function checkVote(): void {
  if (!vote) return;
  for (const i of Array.from(vote.yes)) if (!isPlaying(i)) vote.yes.delete(i);
  for (const i of Array.from(vote.no)) if (!isPlaying(i)) vote.no.delete(i);
  const total = players().length;
  if (vote.yes.size >= needed()) endVote(true, '');
  else if (total - vote.no.size < needed()) endVote(false, 'not enough yes votes left');
}

function status(): string {
  if (!vote) return 'No vote is running.';
  return 'Vote: ' + describe(vote.level) + ' - yes ' + vote.yes.size + ', no ' + vote.no.size +
    ', ' + needed() + ' yes needed. Type !yes or !no.';
}

// ---- the commands ------------------------------------------------------------

interface CommandSpec {
  name: string;
  usage: string;
  help: string;
  handler(req: { player: number, args: string, reply(text: string): void }): string | void;
}

export function levelCommands(): CommandSpec[] {
  return [
    {
      name: 'map', usage: '!map <level>', help: 'change the level (a vote if more than one is playing)',
      handler: function (req) {
        if (req.args.trim().length === 0) return 'Usage: !map <number, E1L3 or part of a name>. !levels lists them.';
        const l = findLevel(req.args);
        if (!l) return 'No such level here. !levels lists them.';
        if (vote) return 'A vote is running already. ' + status();

        const s = session();
        if (s.started && s.episode === l.episode && s.level === l.level) return 'That level is being played now.';

        const count = players().length;
        if (count <= 1) {
          sendMessage(playerName(req.player) + ' changes the level to ' + describe(l) + '.');
          changeTo(l);
          return;
        }

        const failedAt = lastFailed.get(req.player) || 0;
        const wait = Math.ceil((failedAt + FAILED_VOTE_COOLDOWN_MS - Date.now()) / 1000);
        if (wait > 0) return 'Your last vote failed. Wait ' + wait + ' s before the next.';

        vote = {
          level: l, by: req.player, yes: new Set<number>([req.player]), no: new Set<number>(),
          timer: setTimeout(function () { endVote(false, 'time is up'); }, VOTE_SECONDS * 1000),
        };
        sendMessage(playerName(req.player) + ' wants ' + describe(l) + '. Type !yes or !no within ' +
          VOTE_SECONDS + ' s (' + needed() + ' of ' + count + ' needed).');
        checkVote();
      },
    },
    { name: 'level', usage: '!level <level>', help: 'the same as !map', handler: function (req) { return levelCommands()[0].handler(req); } },
    {
      name: 'levels', usage: '!levels', help: 'list the levels you can pick',
      handler: function (req) {
        const levels = offeredLevels();
        const parts: string[] = [];
        for (let i = 0; i < levels.length; i++) parts.push((i + 1) + ' ' + describe(levels[i]));
        // Several short lines: a long one does not fit on the screen.
        for (let i = 0; i < parts.length; i += 3) req.reply(parts.slice(i, i + 3).join(', '));
        req.reply('Pick one with !map <number>, for example !map 2.');
      },
    },
    {
      name: 'yes', usage: '!yes', help: 'vote for the level change',
      handler: function (req) {
        if (!vote) return 'No vote is running.';
        vote.no.delete(req.player);
        vote.yes.add(req.player);
        sendMessage(playerName(req.player) + ' votes yes (' + vote.yes.size + ' of ' + needed() + ').');
        checkVote();
      },
    },
    {
      name: 'no', usage: '!no', help: 'vote against the level change',
      handler: function (req) {
        if (!vote) return 'No vote is running.';
        vote.yes.delete(req.player);
        vote.no.add(req.player);
        sendMessage(playerName(req.player) + ' votes no.');
        checkVote();
      },
    },
    { name: 'vote', usage: '!vote', help: 'show the running vote', handler: function () { return status(); } },
  ];
}

// Players who leave during a vote no longer count.
export function startVoteWatch(): void {
  setInterval(function () {
    try { checkVote(); } catch (err) { log('levels: ' + err); }
  }, 1000);
}
