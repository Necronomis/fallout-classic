# Combat tactics

Two settings in the `[combat_ai]` section of the content config (`game.cfg`, or a chapter's
`game#patch.cfg`) make the computer fight as a group. No Fallout game and no sfall build had them;
they are this fork's own. Both are off by default, and both need `smart_behavior=1`, because they
are built on sfall-E's improved AI (`src/combat_ai_smart.cc`). The code is in
`src/combat_ai_tactics.cc`; the places it is called from are marked `TACTICS` in
`combat_ai_smart.cc` and `combat_ai.cc`.

    [combat_ai]
    smart_behavior=1
    enemy_tactics=1
    companion_tactics=1

Two things hold for every rule below. Nobody gets anything for free: a move made for a tactical
reason is an ordinary walk and costs the action points a walk costs (crippled legs included). And
nobody knows more than it could: a critter reasons about the critter it is fighting, its own team
and, for companions, the player.

## enemy_tactics: everybody who is not in the player's party

### Cover

A critter holding a gun that is done attacking and has action points left walks to the nearest
hex where the critter it is fighting has no clear shot at it, and ends its turn there. Whether a
shot is clear is decided by the engine's own test for a blocked shot: walls and scenery block,
other critters do not. The hex must be within the critter's own weapon range of its target, so it
never hides somewhere it cannot fight from next turn. The search covers the hexes up to 20 away and
gives up after trying the walk to 60 of them.

It only does this against a target that holds a gun or a throwing weapon and can shoot at it right
now. The conditions sfall-E already had still apply: only two-legged critters other than geckos
take cover, a critter told to stay put stays put, and a charger only takes cover when its target
is near.

sfall-E had a simpler version of this step: it looked only at the hex or two directly behind a
piece of scenery close by, and gave the critter 2, 4 or 6 extra action points (by combat
difficulty) that could only be spent on that walk. With `enemy_tactics=1` both are replaced: any
hex in the shadow of anything counts, and the walk is paid for out of the action points the critter
really has left. If the nearest cover is too far for this turn but reachable by the end of the
next, a critter that was hit last turn and is weak or outmatched starts walking towards it, as
sfall-E's critters do towards theirs.

Next turn the critter has to come out again to shoot. sfall-E's AI, finding its shot blocked, walks
along its path towards the target until it can shoot, which from behind a wall can mean running
most of the way to the target. With `enemy_tactics=1` it goes instead to the nearest hex it has a
clear shot from that still leaves it the action points to shoot (of two equally near, the one that
is the better place to shoot from by the spreading rule below). So a rifleman with a wall beside
him steps out, fires, and steps back, every turn. Because it only walks to cover on action points
it had left over, stepping back out normally costs it no attack: the steps out are no more than
the steps in. A critter told to stay put does not step out.

### Cover first

Normally a critter attacks first and hides with what is left. Two kinds of critter look for cover
before anything else: one whose gun is empty and that carries ammunition for it, and one that has
lost more than half its hit points and is not running away. If cover is in reach it goes there,
reloads if it still has the action points, and ends its turn.

This happens only when the critter has no attack to make this turn anyway: it has too few action
points for a shot, or it is out of range or its shot is blocked and it cannot walk to a firing
position and still pay for a shot. A critter that can attack this turn attacks, and takes cover
afterwards under the rule above. It is checked against the target the critter has chosen and the
gun in its hand. The cost of reloading is not counted when judging this, because the engine's own
reload before an attack is often free for an NPC (it charges the 2 action points only when a whole
box of ammunition is used up); so a critter that can pay for a shot is always taken to be able to
attack.

A critter that is already out of its target's sight is not held there: it goes on with its turn
as usual, so two wounded gunmen do not hide from each other for the rest of the fight.

### Flanking

When a critter that fights hand to hand (fists, claws, knives, spears) walks up to a target that
already has one or more of its team-mates standing next to it, it does not take the first free hex
it comes to. Of the six hexes around the target it picks the free one that is furthest round from
its team-mates, so three attackers end up on three sides instead of in a clump.

It considers the hexes it can reach this turn or next. Surrounding is worth one attack to it, but
not its only one: if the nearest hex would let it attack twice this turn, hexes that leave it one
attack are considered too; if the nearest hex allows a single attack, only hexes that still allow it
are. A hex it cannot reach this turn is considered only when it cannot attack this turn anyway, and
only when finishing the walk next turn would leave it as many attacks then as if it had walked
straight up to the target now. To such a hex it walks round the target at a distance, not past it,
so that it does not come to a stop beside the target on the wrong side.

The first attacker to arrive goes to the nearest hex as before. Critters that take up more than
one hex, and critters whose AI is set to stay in place or stay close, do not flank, and nobody
flanks a target that takes up more than one hex.

### Spreading out

A critter about to shoot looks at the hex it is standing on. The hex is bad if a team-mate stands
in its line of fire to the target, if it stands in the line of fire of a team-mate with a gun, or
if a team-mate with a gun is less than three hexes away. If a better hex is at most two steps
away, has a clear shot at the target and is in range, it steps there and shoots from there. Being
in line counts as worse than being crowded.

It only spends action points that would be left over after its attacks: a critter with 8 action
points and a 5 point shot has 3 to spare and may take two steps; a critter with exactly 10 and a 5
point shot has none to spare and shoots twice from where it is. It also will not step to a hex
that drops its chance to hit below the minimum its AI packet accepts. It makes this choice once
for each place it shoots from, not before every shot. A critter told to stay put does not step
aside.

### What does not change

Apart from the one attack a hand-to-hand attacker may trade for a place round its target, none of
this makes a critter give up an attack it could have made this turn. Running away, drug
use, weapon choice, target choice and everything else sfall-E's AI decides are untouched.

## companion_tactics: the player's party

### The player's line of fire

The player's line of fire is the straight line of hexes from the player to the critter the player
last attacked in this fight. Before the player has attacked anyone, or once that critter is dead,
it is the lines from the player to every hostile in sight that the player has a clear shot at. A
hostile is anybody whose team is fighting the player's team: one of them is after the player or a
companion, or the player or a companion is after one of them.

A companion that starts its turn standing on that line steps off it before doing anything else,
to a free hex next to it (sideways if it can), for the one action point a step costs.

A companion never ends a walk on that line, whether it is closing with a target, backing off or
keeping its distance. If the walk would stop on the line it goes to a free hex beside that spot,
or beside its target, that is no further from the target, or stops a step early. If there is
nowhere else to stand it does not move. This is not applied to the walk to an item on the ground
it has decided to pick up.

### No shot through the player

A companion does not make an attack whose line passes through the hex the player stands on. This
covers single shots, bursts, thrown weapons and long melee weapons; an attack on a critter next to
the companion is never held back. Instead it walks to the nearest
hex with a clear line to the same target that still leaves it the action points to attack, and
attacks from there. If there is no such hex it picks another hostile it has a clear line to from
where it stands, choosing by its attack who setting (strongest, weakest, otherwise nearest). If
there is none of those either, it holds its fire this turn.

### Healing the player

When the player is under half hit points (and alive), one companion per round of combat goes to the
player and uses a healing item on them: any item the game counts as a healing drug, such as a
stimpak, a super stimpak or healing powder. It needs to carry one, be able to use items (two-
legged), have a free hex next to the player it can walk to, and have the 2 action points using a
drug costs left when it gets there. Of the companions that can do it and have not had their turn yet
this round, the one with the shortest walk does it; the others carry on fighting. The message window
shows the usual line for a critter using an item, for example `Sulik uses Stimpak.`, and the item is
used up.

The companion's own chem use setting in the party control panel only governs what it takes for
itself. It does not stop it healing the player, and healing the player does not stop it
healing itself by its own rules.

### What does not change

Companions still obey the party control panel. A companion told to stay where it is does not step
off the line, does not walk to a clear line and only heals the player if it is already next to
them. A companion told to stay close goes for a clear line no further from the player than it
already is, or than five hexes if it is nearer than that.
Attack who, run away mode, best weapon and area attack mode work as before.

## How it was checked

`test/scripts/gl_tactest.ssl` (in the project folder, not the engine) builds one small scene per
rule on an empty desert map and writes every critter's hex, hit points and action points to the
debug log at each combat turn. Each scene is run with the setting off and on.
