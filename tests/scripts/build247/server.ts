// Build 24/7 server script: the chat commands and the greeting of the Vienna
// server. Started by NNBuild with --server-js (see vienna/ecosystem.config.js):
//
//   nnbuild ... --headless --startnow --server-js /etc/build247/scripts/server.ts --js-allow fs-read,console --net /p23513 /n0:8
//
// A player types a line that starts with "!" into the chat (T by default).
// Only that player sees the answer. Commands:
//   !help           this list
//   !about          what this server is
//   !map <level>    change the level; at once with one player, a vote with more
//   !levels         the levels one can pick
//   !yes / !no      vote; !vote shows the running vote
//
// Written for NNBuild's built-in TypeScript converter: see "TypeScript support
// and its limits" in the NNBuild documentation before changing it (no switch,
// no type annotations inside arrow functions, return (!x) not return !x).
import { registerCommand, log } from 'nnb';
import { startWelcome } from './welcome.ts';
import { levelCommands, startVoteWatch } from './levels.ts';

const SERVER_NAME = 'Build 24/7 Vienna';

interface CommandSpec {
  name: string;
  usage: string;
  help: string;
  handler(req: { player: number, args: string, reply(text: string): void }): string | void;
}

const commands: CommandSpec[] = [];

commands.push({
  name: 'help', usage: '!help', help: 'list the commands',
  handler: function (req) {
    req.reply('Commands (only you see the answers):');
    for (const c of commands) {
      if (c.name === 'level') continue;   // an alias of !map
      req.reply(c.usage + ' - ' + c.help);
    }
  },
});

commands.push({
  name: 'about', usage: '!about', help: 'about this server',
  handler: function (req) {
    req.reply(SERVER_NAME + ' runs all day on NNBuild, a free multiplayer port of Duke Nukem 3D and other Build games.');
    req.reply('Play in your browser at build247.nukemnet.com. NNBuild: nnb.nukemnet.com');
    req.reply('More classic games online with friends: nukemnet.com');
  },
});

for (const c of levelCommands()) commands.push(c);

let hosting = false;
try {
  for (const c of commands) registerCommand(c.name, c.handler);
  hosting = true;
} catch (err) {
  // registerCommand throws when this computer is not the server of a
  // master/slave match: then the script does nothing.
  log('build247 server script is idle: ' + err);
}

if (hosting) {
  startWelcome(SERVER_NAME);
  startVoteWatch();
  log('build247 server script ready: ' + commands.length + ' commands');
}
