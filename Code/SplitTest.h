#pragma once

class CCoopRules;

// Automatic test helpers, only with -split_test on the command line (Play-SplitScreen.ps1 -TestHelpers).
// Without it nothing here is registered or runs. On the server they are console commands, written to
// Documents\My Games\Crysis SplitScreen\Server\commands.txt; answers go to the server log as [SplitTest]:
//
//   split_test status                    players, health, suit energy, vehicles, protection
//   split_test objectives                the level's active objectives
//   split_test finish                    completes active objectives one after another, from the outputs the level completes them with
//   split_test stop                      stops finish and shoot
//   split_test end                       what leads to the level end: graph nodes, trigger names, positions, token values
//   split_test fire <entity> <node> <port>  activates one output port of a node in that entity's graph
//   split_test scenes                    the level's cutscenes
//   split_test scene <name>              starts one, from the output that starts it in the level
//   split_test down|kill|revive <player> a lethal hit; a death without going down; back on their feet
//   split_test shoot <player> [seconds] [enemy]  puts an armed enemy in front of a player, who then attacks by its own AI
//   split_test ride <player>             seats a player in a ground vehicle more than 60 m from the respawn point
namespace SplitTest
{
bool Enabled();
void Init();
void Shutdown();
// Server, every frame.
void Update(CCoopRules& rules);
}
