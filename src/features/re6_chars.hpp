#pragma once
// RE6's characters played in RE5 (re6_chars.cpp).
#include <string>
#include <vector>

namespace features {
int Re6CharacterCount();
const char* Re6CharacterName(int i);
const char* Re6CharacterKey(int i);    // the archives' key ("leon", "re4leon"...)
bool Re6CharacterFemale(int i);
std::vector<std::string> Re6Costumes(int i);
void Re6Select(int player, int character, int costume);  // character -1: none
int Re6Selected(int player);                             // -1: none
int Re6SelectedCostume(int player);
void Re6PrepareForLoad();              // the chosen archives loaded now (the player's resource list is being asked)
const char* Re6ModelPath(int player);  // the model path to give that player's resource list, or nullptr
int Re6Played(int player);             // the imported character that player plays now (its model given at the last load), or -1
bool Re6ShoulderBinds(int player, float (&out)[4][9]);  // the worn costume's collar bones' / arms' bind turns (5, 6, 10, 11)
float Re6GroundLift(int player);
bool Re6OwnGrip(int player);      // the worn RE Engine costume's left hand put on the handgun by the trainer (measured too far)  // cm the worn RE Engine costume's hips are lifted on the ground (its thighs below Chris's), 0 none
void RegisterRe6Characters();
}  // namespace features
