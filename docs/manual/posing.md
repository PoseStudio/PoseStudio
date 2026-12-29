# Posing

Posing in PoseStudio is direct: you grab a part of the body and move it, and the whole figure answers the way a person's body would. There is no gizmo to find and no chain to set up. This page explains the controls and what the body does with them; [Poses Step by Step](poses.md) shows how to make particular poses, and [Pose Files](pose-files.md) how to save them.

## Grabbing a joint

Move the pointer over the figure and **press the left button on the part you want to move**. PoseStudio picks the skin under the pointer and the joint that moves that skin — the wrist when you click on a hand, the knee or the hip when you click along the thigh — and tints the flesh that joint drives blue, so you always see what you have hold of. The point under your pointer is what you are holding: drag, and that point follows the cursor.

- What you see is what you get: the click lands on the **surface in front**, so a part hidden behind another is never selected through it. Clicking the chest takes the chest, not the shoulder or the arm behind it; to grab the far arm, orbit until you can see it. The same holds between objects: where a prop or a Gaussian splat scene stands in front of the figure, a click there selects that object, not the joint behind it — and a click on a capture or a prop right beside her outline selects it too, rather than her nearest joint.
- Clicking a **joint** itself (a knee, an elbow, a wrist) takes hold of that joint.
- Clicking **along a limb** takes hold of the point you clicked: the far end of the limb segment when you click nearer it (the knee for a thigh, the hand for a forearm), the near end otherwise.
- A click on the **hips** takes hold of the pelvis; a click on the **chest** or the **head** takes hold of the trunk there.
- A click anywhere on the **face** takes hold of the **head**, and the whole head lights up. The face's own bones — the eyes, the jaw, the lips, the brows, the ears — are there for expressions and are not posed: nothing on the face is selected by itself, and no drag turns one.
- A click anywhere on the **palm** or the **back of the hand** takes hold of the **hand**, and the whole hand lights up — the small bones inside the hand are its own flesh, not joints to pose; the same for the **foot** below the ankle (the ball, the heel, the mid-foot).
- A click on a **finger** or a **toe** takes hold of that digit, at the point you clicked. See [Fingers and toes](#fingers-and-toes).
- Joints stay clickable whether the [skeleton overlay](shading.md#the-skeleton-overlay) is on or off. Turn it on to see exactly where they are. A click just outside the body still takes the nearest joint, as long as nothing is in front of it.

A left press that finds no joint orbits the camera instead (in a flat view it does nothing: drag with the middle button to pan, roll the wheel to zoom), and a plain click selects or deselects the model.

## Dragging: full-body IK

**Left-drag a joint** and the body follows. The grabbed point tracks the cursor in the plane of the screen, and everything else is worked out for you, every frame:

- **The feet stay planted.** Standing feet are anchored to the floor — the ball of the foot holds hard, the heel may lift when the ankle runs out, and the toes stay flat. Nothing you drag slides a planted foot.
- **The body balances.** The weight stays over the feet: pull a hand forward and she leans; pull it further and the whole body leans as far as it can and then stops.
- **She steps when she must.** Take the hips, the chest or the head far enough across the floor and the feet step under the body, one at a time, each with a swing and a landing. A step in flight always finishes when you let go.
- **She crouches, kneels, sits and lies down.** Push the hips down and she crouches; take them down and forward and she kneels, the knees landing on the floor and the feet lying flat on their tops behind her, toes back (and the knees staying there when the chest is then pulled forward past her reach: she goes down onto her hands rather than up into a plank); down and back and she sits. Knees, hands, the seat and the head all become supports when they reach the floor and let go again when the body rises off them. See [Poses Step by Step](poses.md).
- **Joints stay within their limits.** Every joint has the anatomical range its figure was authored with — a knee bends one way, a neck turns so far — and a drag never takes a joint past it.
- **Limbs stay out of the body and out of each other.** Arms cross the chest without passing through it, a hand laid on the other forearm rests on it, crossed legs stay apart.
- **She holds still when the pointer does.** Keep the button down with the pointer still and the figure finishes what she was doing — a step in flight lands, an arm comes to hang, a hand turns onto what it rests on — and then stands exactly as she is until the pointer moves again. That holds wherever the pointer is: out of reach, inside her body, against a pin. The moment it moves she follows.
- **Reaching high, and lifting her off the floor.** Pull a hand up past the arm's reach and she rises onto tiptoe — heels up, body tall, the shoulder shrugging no further than a shoulder does; bring it back within reach and the heels come down. Pull steadily further up and, after a moment, she lifts off and hangs from it — the legs come together and hang straight down, knees soft and feet pointed, the free arm at her side; lower her and she lands and stands back up. The hips and the trunk lift her off too: pull the hips, the chest or the head up past where the legs can take her — she rises onto tiptoe first — and a little further, and after a moment the feet let go of the floor and she floats with the cursor, the legs hanging. (A [pinned](#joint-pins) joint is never let go of: against a pin she stays on the floor.)
- **A floating figure stays floating.** Let go of her in the air and your next drag — of a hand, the head, anything — poses her where she floats; nothing pulls her back to the floor until her feet come down to it (lower her by the hips and she lands) or the Ground button drops her. A figure hovering only a few centimetres above the floor is still settled onto it by her next drag. (A lifted figure whose feet still hang is in the air for as long as her soles are — however low her toes hang.)
- **Her hanging feet come down flat.** A lifted figure hangs her feet — heels up, toes pointed — and keeps them that way for as long as she floats. However she comes back down — the [Ground button](#the-ground-button) drops her, you lower her by the hips, or you carry her down with `Ctrl` — they go flat again as the floor nears, and she lands on her soles, her legs under her as they hung. This is for feet still as the lift left them: a foot you have posed since, or pointed yourself, is yours, and she lands on it as you posed it.
- **A hand behind the head** is made the way you would make it: drag the hand up beside the head, then roll the mouse wheel a notch at a time to push it back. Dragged there in one diagonal motion the arm may swing back first and come round late; the path up and then back gives the pose cleanly.
- **A hand laid on the body lies on its palm.** Bring a hand to the hip, the chest, the top of the head, the belly or a knee and hold it there: it turns to lie flat, palm to the body, the way a hand put on the floor does. Point at the place on the body where it should lie; pushed deep into the body instead, it stays on the side it arrived at (see [Body against body](#body-against-body)). Brought to the small of the back it rests on the back of the hand instead — the forearm cannot turn the palm round that far. The hand settles only where it comes to rest; dragged past the body it keeps its angle. A hand that leaves the surface keeps the turn it took there; Reset Joint or the Transform tab's Twist dial straightens it. A hand brought to the hip also takes its elbow out, akimbo — drag the elbow afterwards if you want the arm straight.

The response is deliberately smooth: the figure follows the cursor with a small lag rather than snapping, and a still cursor gives a perfectly still figure. Releasing the button ends the drag; if a step or a landing was still in flight, it completes on its own, and then the drag becomes one entry in the undo history.

### Moving toward and away from the camera

The cursor moves the grabbed point across the screen. To move it **in depth** — toward or away from you — **roll the mouse wheel while the button is held**: scrolling up pushes the point away from the camera, scrolling down pulls it toward you, in steps of about 2% of its distance from the camera. The point stays under the pointer as its depth changes. Orbit to a side view to check the depth you reached.

### Special joints

Some joints have their own way of being dragged, because that is what a person means by moving them:

- **A knee** dragged swings over its planted foot — out, in, forward, back — while the foot pivots on its heel. Pull it up past what the shin allows and the foot lets go, trails, and swings in under the knee; bring it back down and it returns to its spot.
- **Lifting a foot shifts the weight.** As a foot leaves the floor — dragged up itself, or let go of by a raised knee — the hips move over the foot she stands on, the standing leg angles in under her, and the pelvis drops a little on the free side with the chest kept level, so a knee raise, a kick or a foot put up on a step is a stance she could hold. Bring the foot back down and the hips come back. A foot that was already in the air when you took hold of something shifts nothing.
- **Idle arms swing with a stride.** Arms hanging at her sides swing against the legs as the feet step apart or a foot is slid forward — forward on the side of the trailing foot, back on the side of the leading one, as a walker's do, the forward arm's elbow bending a little — and come back as the stance closes. The swing fades as the hips come down, so a lunge keeps its arms at her sides. Arms you have posed are left alone.
- **A stride turns the hips.** Slide a foot forward or back along the floor and the pelvis turns toward the leading leg — the lead hip comes forward as a walker's does — while the shoulders stay square to the way she faces. The turn unwinds as the feet come back together, and a foot lifted into the air turns nothing.
- **Idle arms and hands relax.** An arm that hangs bends a little at the elbow as you pose (the hand resting a little in front of the thigh), and the fingers curl gently into a relaxed hand; a hand coming down onto the floor opens again. An elbow or fingers you have turned yourself are left as you set them; Reset Pose straightens them.
- **Figures that import in a T-pose** (arms straight out to the sides) keep their arms out while you pose the rest: arms held out are posed arms, and only arms hanging at her sides follow the body as it leans, bows and crouches. Drag each hand down to her side first (or turn the shoulders with the Transform tab's dials), and the arms hang and move as they do on figures that import with their arms down.
- **A hand** taken down folds the trunk at the hips as it goes — a bow over softened knees to bring a hand to the knee, a fold at the hips and the knees to reach the floor — the hips going back to keep her balance and the head looking down where the hand goes. Bring the hand back up and she stands up with it.
- **An elbow** dragged swivels about a hand that stays where it is (elbows out, elbows in, an arm tucked); a straight arm's elbow carries the arm.
- **A foot** on the floor dragged along it slides: the hips come between the feet and the sole stays flat. A foot lifted in the air is placed by its leg, the weight going over the other foot; set down from a tilt, its sole rolls flat as it comes down.
- **The hips** dragged sideways sway — the pelvis rolls and the chest stays level; dragged back they hinge so the head comes forward over the feet; dragged across the floor they walk.
- **The head** dragged takes the body with it through the neck — it leans, steps, bows and crouches. To *turn* the head, rotate it instead (below).

### Fingers and toes

**A finger or a toe dragged moves that one digit and nothing else.** Every joint of the digit bends toward the cursor, up to where the digit joins the hand or the foot; the hand, the foot and the whole body stay exactly where they are. It makes no difference whether `Ctrl` is held.

- Take hold of a **fingertip** to curl or straighten the finger; take hold nearer the knuckle to swing the finger from the knuckle.
- A click **selects the joint whose segment you clicked**, and that segment alone lights up: the base, the middle or the tip of a finger, the base or the tip of a toe. The Transform tab names it.
- Pulled beyond its reach, the digit points after the cursor as far as its joints allow and rests there. The joint limits and the floor still hold.
- To move the **hand** or the **foot** itself, take hold of it, not of a digit: the back of the hand, the palm or the wrist; the instep, the heel or the ankle.
- To turn a single finger joint, select it and press `B` (or `S`, `T`) and move the mouse, or use the Transform tab (both below).
- Zoom in before posing fingers. From a view of the whole figure a finger is a few pixels wide, and it is easy to take hold of the hand instead.

## Posing one part: Ctrl + drag

Sometimes you want to move one part and leave the rest exactly as it is. **Ctrl + left-drag** a limb, the head or the torso and only the chain it belongs to follows the cursor:

- **A hand, elbow, foot or knee**: the limb moves, up to where it joins the body — the arm with its collar bone, the leg from the hip. The torso, the head and the other limbs stay where they were. A knee dragged this way swings over its planted foot, as it does in a plain drag.
- **The head or the upper neck**: the neck bends toward the cursor; the chest and everything below stay.
- **The chest, the upper chest, the base of the neck, the collar bones or the belly**: the torso bends — the spine from the grabbed joint down to the pelvis, as one — and stops there. The pelvis and the legs stay exactly where they are; the arms and the head ride the chest. Use it to lean, twist or arch the upper body on a stance you have already set.
- **A finger or a toe**: that digit alone, as in a plain drag ([Fingers and toes](#fingers-and-toes)).

Nothing else happens in this mode: no balance, no step, no lift-off, and the arms and head are not re-posed for you. The joint limits, the floor and the body still hold, so the chain stops where it would collide. Pulled beyond the chain's reach, the part points toward the cursor and rests there. A joint you pinned below the chain holds: pin a hand and Ctrl-drag the chest, and the hand stays where it is while the arm folds or straightens to keep it there — when the arm runs out, the pin stops the chest. Each Ctrl-drag is one undo step, and the wheel's depth control works during it as in a plain drag.

## Moving the whole figure: Ctrl + drag the hips

**Ctrl + left-drag the hips** and the whole figure follows the cursor exactly as she is posed. Nothing is anchored to the floor: her feet, or a knee or a hand she has on the floor, come along. No joint turns, she does not balance or step. Use it to lift a posed figure, carry her across the scene, or set her down somewhere else. (One exception: feet left hanging by a [lift](#dragging-full-body-ik) go flat as you set her down — see *Down* below.)

- **Up and across**: she goes where the cursor goes; roll the wheel while dragging to move her toward or away from the camera.
- **Down**: the floor stops her. She comes down until the lowest part of her pose rests on it and no further. If her feet still hang from an earlier lift — heels up, toes pointed — the floor presses them flat as she comes down, and she is set down on her soles.
- **Your pins hold.** A joint you pinned stays exactly where you pinned it, and its limb gives so that it can: pin a hand and move the body, and the arm bends or straightens to keep the hand in place. When the limb has no more to give, the pin stops the body there. A pin on the hips or the torso holds the whole figure where she is.
- A figure left in the air stays in the air. Press the [Ground button](#the-ground-button) to drop her onto the floor.
- The move is one undo step, like any drag.

To pose the torso with the whole body answering — lean, bow, crouch, walk — drag it without `Ctrl`; with `Ctrl` the torso bends alone over a still pelvis (above).

## Moving several joints together: Shift

Some poses are made with two hands at once — hands on a bar, a push against a wall, both arms raised — or with a hand and a foot together. **Shift + click** a joint to add it to the selection (Shift + click it again to take it out), then **Shift + drag** any of the selected joints and they all move together, each by the same amount, through the joint you pressed. The body answers exactly as it does to one joint: the feet stay planted, she balances, steps when she must, folds or crouches under a push, and rises onto tiptoe under a pull beyond reach.

- The selected joints light up together. The one you press is the one the drag plane passes through and the one the body's policy is read from; the others keep their offset from it.
- Both hands raised rise together with the body standing; both hands pushed forward lean her and walk her; both hands brought down fold her at the hips; both knees pushed forward swing over their planted feet.
- A plain click on any joint, or on empty space, selects one joint alone again. A Shift + click on a finger or a toe selects that digit alone (digits are posed on their own), and a click on the face stands for the head.
- `Ctrl` + drag is not a group gesture: it moves the pressed joint's chain, or (by the hips) the figure, as described above.
- A group drag is one undo step, and the wheel's depth control works during it.
- The [Transform tab's](#turning-several-joints-at-once) dials and `B` / `S` / `T` turn every selected joint too — select the spine's joints from the hips to the chest and one Bend dial curls the whole back.

## Turning a joint with the mouse: B, S, T

To turn one joint and nothing else — fold a knee, tilt the head, twist a forearm — select it (click it), then press one of three keys. They work whichever panel you last clicked in, and they are also on the menu, under **Edit → Turn Joint with Mouse**:

| Key | Turns |
| --- | --- |
| `B` | **Bend**: the joint's natural direction. A knee or an elbow folds, a finger curls, the spine and the head bend forward. |
| `S` | **Side-Side**: its secondary direction. A thigh moves out to the side, an arm is raised or lowered, the head tilts. |
| `T` | **Twist**: the turn about the joint's own length. A forearm or a thigh rotates, the head turns. |

These are the same three motions as the dials of the [Transform tab](#the-transform-tab). While the mode is on, a badge under the viewport strip names it, the pointer becomes a four-way arrow, and **moving the mouse turns the joint — no button held**, wherever in the PoseStudio window the pointer is:

- **Move the mouse the way the limb should go.** The limb's far end follows the pointer's movement: with a knee selected in a side view, moving the mouse toward her back folds the shin back.
- For a **twist**, and for a bend that goes straight toward or away from you in the current view, move the mouse **right for more and left for less**.
- **Left click** (or `Enter`) keeps the result. The click belongs to the mode: whatever is under the pointer is not clicked.
- **`Esc`**, a **right click**, or the same key again puts the joint back as it was.
- Pressing another of the three keys drops what the running one did and starts that one. To combine two, click to keep the first, then press the next key.
- The mouse wheel still zooms while the mode is on, and the mode is not available in the middle of a drag.

Rotations stop at the joint's limits, and a rotation that would push a limb into the body stops at the body. Only the selected joint turns — or, with several joints selected (Shift + click), each of them by the same amount, as the dials do ([below](#turning-several-joints-at-once)): no balance, no planted feet (press the [Ground button](#the-ground-button) afterwards if the feet left the floor). Each kept turn is one undo step. The keys are live only while the selected joint has that motion (an elbow has no Side-Side), and a text field you are typing in keeps its letters.

## The Transform tab

The **Transform** tab on the side panel places the whole figure and sets the selected joint's rotation by number.

### Placing the figure

The **Figure** group at the top of the tab moves and turns the active figure as a whole, as she is posed — or, with a static object selected and no figure active (an OBJ, a [Gaussian splat scene](importing.md#gaussian-splat-scenes-ply-splat-spz)), that object:

| Row | What it does |
| --- | --- |
| **Left-Right** | Moves her to her left (positive) or right, in centimetres. |
| **Up-Down** | Moves her up or down. The [Ground button](#the-ground-button) puts her back on the floor. |
| **Back-Forward** | Moves her forward (the way she faced when imported) or back. |
| **Turn** | Turns her about the vertical, in degrees: 0 faces the way she was imported, positive turns her toward her left. |
| **Tip** | Tips her forward (positive, face down) or back, about her own left-right axis. |
| **Tilt** | Tilts her toward her left (positive) or right, about her own front-back axis. |
| **Scale** | A static object's size, in percent of the size it was imported at. A figure keeps her own size: the row is off for her. |

The three rotations compose in that order — turn, then tip, then tilt — each about her own axis as she then stands, and all three are about the hip joint, so a turn alone keeps the feet at their heights. The rows are scrub fields like the dials below them, and each scrub or typed value is one undo step. The three position rows take any distance: a drag across one covers ten metres, and a longer move is typed. The place and the rotation are part of the pose: a pose file and a project carry them, and **Reset Pose** puts her back where she was imported, upright and facing the way she came. A `Ctrl` drag on the hips moves her the same way with the mouse, and the Ground button drops her to the floor from any height. For a static object the rows read and set its placement directly rather than a pose: those edits are not undoable and a pose file does not carry them, and Reset Pose leaves the object where it is. A project does carry them, so moving, turning or scaling an object counts as an unsaved change.

### The selected joint

Below the Figure group the tab shows the selected joint's rotation as three dials. Click a joint on the figure; its name appears with:

| Dial | What it turns |
| --- | --- |
| **Bend** | The joint's natural direction: a knee or an elbow folds, a finger curls, the spine, the neck and the head bend forward, a thigh or an upper arm swings forward. |
| **Side-Side** | Its secondary direction: a thigh moves out to the side, an arm is raised or lowered, the spine leans to one side. |
| **Twist** | The turn about the joint's own length: a forearm or a thigh rotates, the head turns. |

Every dial reads on the same scale, whatever the joint:

- **0** is the rest pose — the joint as the figure was imported.
- **100** is fully bent: the joint's limit in that direction.
- **Negative values** bend it the other way, in the same proportion, and stop where the joint's other limit is. A knee that folds a long way and straightens only a little past straight reads from about -7 to 100; a joint that turns equally far both ways reads from -100 to 100.

The dials are scrub fields like the ones on the Environment tab: drag left or right across one to change it, or click it once to type a number (`Enter` confirms, `Esc` cancels). A plain drag moves in **whole numbers**; hold **Shift** while you drag for fine control in **tenths** — 17.1, 17.2, 17.3 — at a tenth of the speed. You can press or let go of Shift in the middle of a drag. A dial shows a tenth only when the value has one: 17, or 17.3. The bar fills from the rest pose toward the value, to the right for a positive value and to the left for a negative one. The small button beside a dial returns that one dial to 0, and **Reset All** returns all three.

- The figure moves as you scrub. A dial turns the one joint and nothing else follows: no balance, no planted feet. Press the [Ground button](#the-ground-button) afterwards if the feet left the floor.
- A dial stops at the joint's limits, and at the body: a rotation that would push a limb into the torso or another limb stops there, and the dial shows where it stopped.
- A dial the joint does not have is greyed out. An elbow and the end joints of the fingers only fold, so their Side-Side is disabled.
- On a left and a right joint the same value gives the mirrored pose: 50 on both thighs' Side-Side moves both legs outward.
- The dials follow the figure. Drag a joint in the viewport, turn it with `B` / `S` / `T`, undo, or load a pose, and they show the selected joint's new rotation — to the tenth, since a joint posed that way rarely lands on a whole number. A plain drag of the dial takes it back onto whole numbers.
- Each scrub, each typed value and each reset is one undo step.

### Turning several joints at once

Select several joints with **Shift + click** (see [Moving several joints together](#moving-several-joints-together-shift)) and the dials turn all of them: the tab names the last joint you clicked and how many more are selected, shows that joint's values, and a change of a dial moves **every selected joint by the same amount on its own scale**. Select the lower and upper abdomen and the two chest joints, drag Bend to 40, and the back curls evenly from the hips to the shoulders, each joint 40% of the way to its own limit; select both thighs and Side-Side spreads the legs together, mirrored.

- The joints keep their differences: a joint already bent further than the others stays that much further. A joint at its limit stops there while the others go on.
- A selected joint that does not have the motion (an elbow's Side-Side) sits it out.
- The button beside a dial, and **Reset All**, take every selected joint back to its rest pose.
- `B`, `S` and `T` turn the selection the same way, following the joint you clicked last.
- The whole change is one undo step.

## Joint pins

A **pin** holds a joint exactly where it is through every later drag: a hand kept on a hip, a foot that must stay on its spot, hips held on a chair.

- Select a joint (click it) and press **`P`** to pin it; press `P` again to unpin. The context menu (right-click a joint) offers **Pin Joint**, **Unpin Joint** and **Unpin All Joints**.
- Pinned joints show an **orange marker**. While you drag, the feet the body is standing on show smaller **cyan** markers — those are the drag's own contacts, not pins.
- A pin holds both the joint's place and its orientation, to microns, under any drag of another joint — whichever joint that is. Pin both hands and drag the chest: the hands stay where they are, the arms bend or straighten to keep them there, and when an arm has no more to give the pins stop the chest. Pin a toe and drag its foot: the foot turns about the toe, heel up. Pin a fingertip and drag its hand: the hand turns about the fingertip. Only dragging the pinned joint itself moves it.
- **A pin keeps her down.** Pulling a hand, the chest or the hips up [lifts her off the floor](#dragging-full-body-ik) — but not against a pin: where lifting her would stretch a pinned arm or leg past its length, or the pin is on the hips or the torso, her feet stay on the floor and she rises only as far as the pin allows. A pinned limb with room to give lets her come up — pin both hands overhead and pull the chest up, and she does a pull-up. To lift her freely, unpin first.
- **Pinning the hips makes a seat.** PoseStudio knows nothing about chairs, so this is how you tell it that something holds her up: sit her down by the hips, pin them, and pose the rest — balance and stepping stand down, and the pelvis rocks under a chest lean like a seated person's.
- Pins are part of the pose: they are saved in [pose files](pose-files.md), and undoing a drag restores the pins of that moment.

## Pinning joints together

A pin holds a joint to a place in the scene. **Pin Together** holds joints to *each other* instead, and to nothing else: two hands kept together, a hand kept on a knee or on the other wrist, both hands on a staff, a bat or a steering wheel. The joints stay the distance apart they are, wherever the body goes — pull on one arm's elbow and its wrist takes the other wrist, and that arm, along.

- **Select the joints**: click the first, then `Shift` + click the others (the same selection that [moves several joints together](#moving-several-joints-together-shift)).
- Press **`Shift+P`**, or right-click one of the selected joints and choose **Pin Together**. A **violet line** now links the joints, with a small violet marker at each end — and each end can be [moved](#moving-a-pin-point) to anywhere on the body.
- **Pose as usual.** Drag an elbow, a hand, the hips, the chest: the joined joints keep their distance and both limbs give to make it so. `Ctrl` + drag of one joined hand moves that arm *and* the arm it is joined to, the body still.
- **To release them**, select the same joints and press `Shift+P` again (the context menu now says **Unpin from Each Other**) — or select just one of them and press `Shift+P`, which releases everything that joint is pinned to. **Unpin All Joints** in the context menu clears these together with the ordinary pins.

### Moving a pin point

A joined pin is made between the two *joints* you selected — for a hand that is the joint at the base of the hand. But it can be attached anywhere on the body: two hands held together often meet at the wrists, a little way up the forearm; a palm rests on a hip. Each end of the violet line is a **pin point**, and you move it by dragging its marker:

- **Rest the pointer on a marker.** It lights up and the pointer becomes a hand: the marker is a handle.
- **Press on it and drag it over the body.** The pin point follows the pointer and lands *in the middle of whatever part is under it* — inside the wrist, not on its skin — and belongs to that part from then on: put on the forearm, it rides the forearm. Let go where you want it.
- **Turn the mouse wheel while you hold the marker** to choose how deep it sits: wheel down brings it to the skin on your side, wheel up pushes it toward the skin on the far side.
- **Nothing is posed and nothing holds the point back.** The violet line simply becomes as long as its two ends are apart, and the next drag keeps that length. Drag one end from the hand to the hip and the line stretches across; the figure does not move.
- **A point dropped on a finger, a toe or the face** belongs to the hand, the foot or the head: those small parts are posed on their own, and the point stays where you put it while they move.
- **Right-click a marker** for **Move Pin Point Back to Joint**, which returns that end to where it started, and **Unpin from Each Other**, which releases the joined pin.

The joined pin still belongs to the joints it was made on: select those joints and press `Shift+P` to release it, wherever its ends have been moved to. Each marker drag is one undo step.

Two things to know while dragging a marker: the point goes to what the pointer is *on*, so orbit until you can see the place you mean (a forearm seen end-on is hidden behind its hand); and a plain press on a marker picks up the marker, not the joint under it — press anywhere else on the hand to drag the hand, or hold `Shift` or `Ctrl`, which never take a marker.

### A few things worth knowing

- **What is kept is the distance between the two pin points, as each drag finds it.** Bring the wrists close together before you join them and they stay together; join two hands held apart and they behave as if holding a bar. The pair may turn any way about each other — only how far apart they are is fixed.
- **Three or more joints** pinned together are joined pair by pair, so they keep their whole shape — a triangle, not a chain.
- **An ordinary pin and a joined pin work together.** Pin one wrist to its place with `P` and to the other wrist with `Shift+P`: the first stays where it is and the second can only swing around it.
- **The Transform dials and `B` / `S` / `T` do not hold a pin of either kind** — they turn one joint, and nothing answers. If you move a joined joint that way, the next drag simply keeps the new distance.
- A finger's or a toe's joint cannot be joined (they are posed on their own), and the joints must belong to the same figure.
- Joined pins are part of the pose, like ordinary pins: one undo step to make or release, saved in [pose files](pose-files.md) and [projects](project-files.md).

## Body against body

While you drag, the figure's body parts stop at each other's **skin** — her own skin, in the shape the figure has, so a foot is as wide as her foot and a heavy thigh is a heavy thigh:

- **A hand or a forearm stops on a leg.** Push a hand into a thigh and it comes to rest on it; pull it on across the lap and it stays on the skin — sliding along the thigh where the pointer leads it past, resting against it where the pointer goes straight in — and never goes through.
- **A leg you move stops at the other leg — and the thighs press together.** A foot stops against the other foot, a shin laid across the other lies on it, and a knee drawn in toward the other knee brings the thighs together: thigh flesh is soft, and where the two meet it gives (by about a quarter of the thigh's own thickness, up to 3 cm, more on a full thigh than a slim one, nothing at the bony knee), so the legs close along their length instead of meeting only high up in a V. A foot or a shin stops against the torso and the head too.
- **A hand stops on the other hand and arm, and a wrist on the other wrist**, at the skin: while you drag a hand or an arm, the two forearms meet at their real skin, and so do a forearm and the other upper arm — crossed arms lie on each other. (An arm left hanging at her side is kept clear by a simpler, rounder shape, a few millimetres off its skin.)
- **Limbs that are pinned to each other stay out of each other.** Wrists [pinned together](#pinning-joints-together) and pulled down into the lap rest on the thighs and stay on them through a crouch; joined ankles, or a hand joined to its thigh, do the same. Between two limbs that are pinned to each other every part is kept out of every other — forearm against forearm, shin against shin.
- **A hand or a forearm comes to rest on the torso itself — and on the head.** Bring a hand to the small of the back, the belly, a hip or the chest and it lies on the skin there, not a few centimetres off it; bring it to the cheek, the forehead, the chin, the side of the neck or the top of the head and the palm rests on the face, the neck or the crown, flat on what it lies against. Her head stays where it is while you do — her own hand does not push it aside — so with the pointer inside the head the hand rests on the skin over the pointer, a few centimetres from it. Brought to the chin, a cheek or the neck, the hand may go on turning onto the skin for a moment after the pointer stops. (On the oldest figure generations the shoulder runs out of its range before the palm lies quite flat on top of the head; bring the hand over the head rather than up through it, or raise the elbow afterwards.) **The upper arm and the elbow rest on the side of the body when you move them**: drag an elbow in to the waist, behind the back or across the chest — or turn the shoulder with the Transform dials or `B` / `S` / `T` — and the upper arm lies along the side of the chest instead of sinking into it, giving into it by half a centimetre or so, as an arm pressed to the body does (nothing at all in the armpit, where the arm's skin runs into the chest's). While you drag the *hand*, the elbow and the upper arm are kept off the torso by a simpler, rounder measure and can sink into its side a little — held at its skin they would push her body away from her own hand — so to settle an upper arm against the body, drag the elbow last. An arm [pinned to something](#pinning-joints-together) (joined wrists, a hand joined to a knee) keeps the simpler measure whatever you drag. A knee or a foot stops on the torso and the head as well, and an arm stays out of the other arm.
- **A breast gives way to an arm or a hand** while the soft body is on — see [Soft breasts](#soft-breasts). With it off a breast is as firm as the rest of the torso, and a hand stops on it.

Where the pointer goes *inside* the body, the part you hold waits on the surface, on the side it came from, and follows again when the pointer comes back out. It slides along the surface after a pointer that moves across it, but a pointer taken straight through to the far side leaves the part resting where it met the body: to put it on the other side, lead it round. A hand pushed into the belly from the front stays on the front of the belly however deep the pointer goes. A pointer that is only a little way under the surface is taken to mean that place *on* the surface: drag a hand in one stroke from the hip to the top of the head and it meets the side of the head on the way, slides on over it, and comes to lie on the crown. While the pointer is still and the part has arrived, the part is still. A part may press into another by a fraction of a millimetre, no more — except where flesh gives: one thigh into the other, and a limb into a breast.

A few things worth knowing:

- **Fingers give.** A drag of the hand does not pose its fingers, so they are held softly: the palm and the wrist stop on the skin, a fingertip may dip into it a little, and the fingers of two hands held or pinned together can pass through one another. Pose the fingers themselves where it shows.
- **A hand laid high on the chest may stand a little off it.** With the elbow hanging low, the forearm comes to rest on the chest — or on a breast — before the palm does, and the palm stays one to three centimetres off. Drag the elbow forward or outward and the hand comes down. (The body is not leaned away from its own arm to make room — by a few centimetres at most, on a short-armed, full-chested figure.)
- **On a very full figure the arm may not reach round.** To lay a hand on the front of a large belly, or under a large bust, the arm has to wrap round the body, and the shoulder runs out of turn before the hand arrives: the hand stops a few centimetres short and the body bows toward it. Drag the elbow outward and forward first, then the hand. Where a full breast rests on the belly there is no room under it for a hand to come up. And a hand **joined high on a thigh** (see [Pinning joints together](#pinning-joints-together)) can be caught between the thigh and a full belly as the figure crouches — the crouch stops there; join the hand nearer the knee.
- **Pressed hard, an arm goes round what it cannot go through.** A hand pushed far into the chest or the belly does not sink in: it rests there, and if you keep pressing the arm finds its way over — the elbow may lift to shoulder height. Ease the pointer back out and it comes down again.
- **An elbow or a knee can be stopped too.** On all fours with the knees drawn up beside the arms, an elbow swung outward comes to rest against the shin. Move the leg, or take the elbow another way.
- **The body can be stopped by a limb you posed.** Hold the forearms out in front of the thighs and take the hips down: they go until the thighs meet the forearms, and stop there — an arm you have posed is not pushed out of the way. Move the hands first, or drag a hand along as you go. (Joined hands resting in the lap are no such obstacle: they ride the thighs as the hips go down.)
- **An overlap the pose already has is not torn apart.** If a drag begins with two parts in each other — a loaded pose, a joint turned with a dial — it keeps them from going deeper and lets go of the overlap as they come apart.
- **The Transform dials and `B` / `S` / `T`** stop a joint's turn where its limb would go into another part. Loading a pose, Reset, Mirror and Undo set poses exactly as they are.
- **Two legs that both stand are held more loosely.** When neither leg is the one you are moving — the knees of a deep sit or a crouch coming together as the hips go down — they are kept apart by a simpler measure that lets the knees sink a few centimetres into each other. Drag a knee out a little to part them: a leg you move stops at the other's skin.
- **Arms that hang idle are not held.** An arm you are not dragging hangs by its own rule and keeps out of the torso, but a body that crouches or sits *into* its hanging arms can still pass through them. Take hold of the hand and put it where it should be — a hand you have placed or pinned is held.
- **Heavy contact costs a little more to work out.** Where a lot of skin presses on skin at once — wrists and ankles both pinned together, the hands pulled hard down into the lap or the chest bowed over them — each step of the drag takes more work than it does in open space. On an ordinary computer the figure keeps up with the pointer; in the deepest part of such a drag — the joined forearms lying against the belly while the chest bows over them — a single step can take as long as two frames, and on a slow computer she may trail the pointer for a moment — she catches up when the pointer stops.
- It is worked out from the figure's shape as it was imported. The soft body's jiggle and the squash of a [folded knee or elbow](#folded-knees-and-elbows) are not counted (a breast under a limb is the one exception), and whatever is skinned to the figure — clothing or hair that came as part of her — counts as her body.

## The Ground button

A pose that bends the knees lifts the feet off the floor, because the hips stayed where they were. The **Ground** button on the viewport strip drops the active figure so the lowest point of its current pose rests on the floor — animated as a real fall (a metre takes about half a second). A figure sunk below the floor is lifted out at once. A figure you lifted off the floor and let go of, her feet still hanging, lands on flat feet: they level out during the fall, and the drop is measured to her soles. Grounding is refused while you are dragging. It is a pose edit like any other: one undo step (`Ctrl+Z` puts her back where she was), saved with the pose in a [pose file](pose-files.md), and taken back by **Reset Pose** along with everything else.

**With a prop selected** — an `.obj`, a static model from another format, a Gaussian splat scene — the button sets *that object* on the floor instead: its lowest point comes to rest on the grid in one step, with no fall. Like the object's rows on the Transform tab this is its placement, not a pose: it is not an undo step, and it counts as an unsaved change of the project.

**She lands like a person.** A figure that comes down on her feet absorbs the landing: her knees fold, her hips dip over her planted feet, and she comes back up — all in under half a second. Arms that hang at her sides swing with the landing: forward as she comes down, the elbows bending a little, then back a little past hanging, settling over a second or two. The higher the drop, the deeper the dip and the wider the swing: a few centimetres' drop barely bends the knees, a drop from a metre or more is a real knee bend. It is for the eye only. When it is over she stands in exactly the pose you dropped her in: the dip and the swing leave no trace, and undoing the drop is the one undo step.

- There is no bounce when she lands on anything but her feet — her knees, her hands, her seat — or when her hips are [pinned](#joint-pins).
- Only arms that hang swing. An arm you have posed — raised, on a hip, folded at the elbow — stays as you posed it.
- Clicking, pressing a key or starting any edit while she is still falling, dipping or swinging her arms finishes it at once.

Figures import standing on the floor, so you rarely need this after an IK drag: planted feet keep the figure on the ground.

## Reset and mirror

The **Edit** menu offers five utilities, each one undo step; the context menu (right-click a joint) offers the three that act on one joint — **Reset Joint**, **Reset Limb** and **Mirror Limb to Other Side** — and **Reset Pose**, which returns the whole figure you right-clicked (it is offered on a right-click anywhere on a figure):

| Utility | What it does |
| --- | --- |
| **Reset Selected Joint** | Returns the selected joint to its rest rotation. On the hips it returns their rotation and keeps the figure where she stands; Reset Limb from the hips, and Reset Pose, take her back to where she was imported as well. |
| **Reset Limb** | Returns the selected joint and everything below it. |
| **Reset Pose** | Returns the whole figure to its rest pose — the figure as it was imported. |
| **Mirror Pose** | Swaps the body's left and right sides: a pose that leans left leans right. |
| **Mirror Limb to Other Side** | Copies the selected joint's pose, and everything below it, to the matching joint on the other side — pose one arm, then mirror it to the other. From a centre joint such as the chest it mirrors both sides. |

Pins are left alone by all five. On the Edit menu an entry is greyed while it has nothing to act on: the three per-joint ones until a joint is selected, Reset Pose and Mirror Pose until there is a figure to pose.

## Undo and redo

**Edit → Undo** (`Ctrl+Z`) and **Redo** (`Ctrl+Y`, or `Ctrl+Shift+Z`) walk one history of everything you changed: each drag, each rotation, each dial change on the Transform tab, each pin toggle, each utility, each drop to the ground and each pose file loaded — and each lighting change on the Environment tab, each [material](materials.md#undo-and-projects) edit, each change to a [light](lights.md) or a [camera](cameras.md), each change on the Render window's Cartoon and Post Processing tabs, and each hair fitted, replaced or removed. An entry is recorded when a gesture ends, so a long drag is one step. Deleting a model cannot be undone, and that model's own steps — its poses, its material edits — leave the history with it; everything else stays, so a lighting change made before the delete can still be undone. Deleting a light is an undo step like any other change to it.

## Several figures

You can import as many figures as you like. Posing addresses the **active figure** — the one whose joint you clicked last — and the utilities, the pins, the pose files and the Ground button all act on it. Click a joint on another figure to make that one active. While a model that is not a figure (an `.obj`) is the selection, the posing utilities have nothing to act on — the Edit menu greys them — and the Ground button sets that object on the floor.

## What the figure knows

Everything the body does comes from the figure you imported, not from PoseStudio's guesses:

- **Joint limits** are the ranges authored in the figure. Locked channels (a twist bone's bending axes) never move.
- **Correctives** — the sculpted shapes that fix a deep elbow or knee bend — blend live while you drag, so the mesh looks right at every frame.
- **Body proportions** set every threshold: a small character crouches, steps and kneels at her own scale.

## Soft breasts

A figure's breasts follow the pose. Bend her forward and they hang forward and out; lie her on her back and they flatten and settle outward; on her side they fall toward the lower side — the upper one draping across the chest, further than the lower one falls outward, until on a full bust it comes to rest on the lower one, the two pressed together — rolling with the fall; lying face down on the floor they rest on the floor, pressed a little flatter under her, and held face down above it they hang; hang her from a hand and they fall toward the head — all of it the more the fuller the bust. While you drag they lag the chest as a quick move begins and bounce as it stops — each breast by its own movement, so a quick roll or twist of the chest moves the two differently —, and when she lands from the [Ground button](#the-ground-button) they drop with the landing and spring back, as her arms swing forward and back with the dip. **The bounce runs on by itself** once the mouse button is up, until it settles: press again while the breasts are still moving and the next drag carries on from where they are, rather than stopping them dead. The **Transform** tab's dials, `B` / `S` / `T` and the Figure group set them moving too — bend the spine forward with a dial and the breasts lag the turn and swing to their new hang. (A pose loaded from a file, Undo, Reset and Mirror put them straight where the new pose has them: those are not movements.) The buttocks and the thighs behave the same way. Nothing of this is in the pose: pose files, undo, the Transform tab and the joints you pick read exactly as before, and a pectoral you turn by hand adds on top.

How much they move depends on the breast the figure actually has, read off her mesh at import: a full breast moves the whole amount, a small one less, a flat chest (a male figure, a child) not at all.

It works on every rigged figure, whatever file she came from. Where the rig has breast bones — the native figures and the character-creation exports do — those bones carry the motion. Where it has none — a biped or motion-capture skeleton, most game and avatar rigs, whose breasts are simply part of the chest's skin — PoseStudio finds the breasts on the chest itself at import and moves the skin there directly, with whatever she wears that is skinned to the chest. Such a breast is carried a little less far across the chest in the extreme poses (the upper breast when she lies on her side) than a bone carries it: skin that is moved directly must not be folded over the still skin beside it.

The breast moves as one piece — it shifts and hangs with a slight tilt, it does not swing like a bag — and in a bow it is drawn out toward the floor with the nipple leading. **It carries a little weight**: standing, a breast rests a little lower down the chest than the shape it was sculpted in, the nipple tipping a little down — about 9 mm on an average bust, about 20 on a full one — and lying on her side it falls a little further toward the lower side; on her back nothing changes, gravity there pressing into the chest. Every bounce happens about that rest. The **Weight** dial of the Soft Body Physics tab sets how much (0 keeps the sculpted shape). The amount is the breast's own: a large bust hangs and bounces a great deal, a modest one a little, a flat chest not at all. The bounce is speed-dependent and firm: a quick move sets the breasts moving once and settling — the faster the move, the more — a slow or a trembling one does not move them at all, and the two breasts never move quite together. It goes mostly up and sideways, and only a little down: a breast at rest already hangs near the end of its stretch, so a quick move or a landing stretches it a few millimetres further down — a little more on a full bust — before it springs back up, and no further; and it never goes in and out: the breast moves as a solid mass inside the skin, not as a bag swinging from its top, and how far it hangs out from the chest follows the pose alone. A full bust moves more than a modest one, but its bounce has a ceiling: past a few centimetres the tissue holds, however full the breast. When she lands from the Ground button her breasts dip and spring up once, her knees take the landing, and her hanging arms swing forward with the elbows bending before they settle. The Soft Body Physics tab turns it off or scales it (see [The Soft Body Physics tab](#the-soft-body-physics-tab)).

**A limb moves a breast out of its way — and squashes it.** Lay a forearm across the breasts, press a hand onto one, or bring a hand or a forearm up from underneath, and the breast gives, where the arm used to pass straight through it. It does not just slide aside: it **changes shape**, a little like a bag filled with water. Lifted from below, its underside rises on the arm, its top stays where it is attached, and it swells forward and to the sides; pressed from the front it flattens against the chest and spreads; pushed from the side it leans over from its base toward the other breast. **And it dents where the limb lies**: the skin under a palm, a fingertip or a forearm is pressed in to the limb's shape and drawn down softly round it, so a breast takes the impression of what presses on it rather than only moving away. **The fuller the breast, the more it does**: a full bust lifts, flattens, bulges and dents far more than a modest one — it takes up to half of a press as a dent, where a small one takes a fifth and mostly just moves. **A large breast held up from below is lifted, and flows over what holds it up**: bring a hand or a forearm up under a large or very large breast and it rides up on it, its weight resting on the arm — like a bag of soft tissue — while its underside takes the shape of the hand or the arm and the skin beside it comes down over the front of it — where the arm really touches it: a breast is never drawn toward a limb that only comes near. A hand can be brought right up under it, to the fold, and cups it there. The nipple keeps pointing forward rather than tipping up, and the higher the arm goes, the more the breast is lifted. It gives as far as a breast of its size can — about a third of its own height upward, less downward, up to half its depth into the chest — and past that it is firm, and the limb comes to rest on it as on any other part of the body. Near the chest wall — at its sides and above it — a breast is firm from the start: that is where it is attached. **It moves only as far as the limb has pressed into it, and it moves smoothly**: the breast follows the limb a moment behind it — quickly as the limb presses in, more slowly as it gives way — and comes to rest without a bounce, so an arm that merely brushes it barely moves it, and nothing about it changes until something really touches it. Its own jiggle carries on underneath as it always did, and a breast that only jiggles keeps its shape. Take the limb away and the breast eases back to where it was. This works while you drag, with the Transform dials and with `B` / `S` / `T`, for an arm, a hand, or a leg brought up against the chest. The **Squish** dial of the Soft Body Physics tab sets how much the shape changes and how deep it dents (at 0 the breast moves as one piece, with no dent, and gives only as far as it can bounce; 100 is the calibrated amount; up to 200 for more), the **Softness** dial scales it with everything else the breasts do (at 0 a breast does not give or dent at all), and it is off with the soft body.

A few limits. A **finger** only nudges a breast by a few millimetres; beyond that it presses a dimple into it — it is the palm, the forearm or a leg that moves a breast. A dent lies under the limb that makes it, so most of it is hidden by that limb: what shows is the skin drawn down round its edges, and the breast moving less than it would without one. A limb pushed **deep** into a breast's body — fingers coming up into a very full bust from below — is not dented round but moves the breast, and on the fullest busts a fingertip can stay a few millimetres through its front. Squeezed between two limbs — a hand on top of it and a forearm underneath, or the palm and the fingers of one hand — it settles between them and both sink into it a little; and a hand that *grips* a full breast from both sides, the forearm lying over one side and the thumb round the other, sinks into it a little where the breast cannot move away from both — as does a forearm that lies *through* the near breast while its hand lifts the far one, on a very full bust. A hand pressed into a breast goes its last few centimetres in just after you stop moving the pointer, and because the breast follows a moment behind, a limb moved quickly into it shows inside it for an instant before the breast has made room. A breast keeps to the side of a limb it is on: lift it with a hand and it stays lifted while the hand goes on up, until the hand has gone further than the breast can follow — then it slips off and settles against the hand from the other side, as a real one does. An upper arm pressed hard against the side of a breast, where the breast is attached, can still sink into it a little. And a pose loaded from a file, or brought back by Undo, is read afresh: the breast then lies whichever way round the limb is the shorter.

## Soft buttocks

A figure's buttocks jiggle with the hips' movement — sideways about half as far as the breasts, up and down about as far — and never hang: a pose by itself — a bow, a sit, lying down — leaves them exactly as sculpted. A quick drag of the hips or a landing from the Ground button sets them swaying and settling, sideways and up and down, a drop spreading them a little; a slow drag moves them not at all. Each cheek moves on its own, by how sharply that cheek itself was moved (a quick turn of the hips swings one more than the other), the two sharing the cleft where they meet, and the fold under them is shared with the thighs, so nothing there moves twice. It works on every rigged figure, whether or not its rig has a bone there, and as with the breasts nothing of it is in the pose or a pose file. The Soft Body Physics tab has its own switch and Softness dial for them (see [The Soft Body Physics tab](#the-soft-body-physics-tab)).

## Soft thighs

The flesh of a figure's thighs jiggles with the legs' movement, and like the buttocks it never hangs: a pose by itself leaves the thighs exactly as sculpted. A leg swung or a foot placed quickly, a jolt of the hips, a step, a landing from the Ground button — each sets the thigh's flesh swaying across the leg, or sliding a little down it and back at a landing, and settling within a moment; a slow drag moves it not at all. Each thigh answers to its own movement: a leg swung by itself, and the leg the hips carry along as they shift their weight, each jiggle by how sharply their own thigh moved. The middle of the thigh moves most — its inner side and the back of it more than the firmer front and outer side — fading out toward the knee, which does not wobble, and toward the hip, where the buttocks take over. It works on every rigged figure and nothing of it is in the pose or a pose file. The Soft Body Physics tab has its own switch and Softness dial for the thighs (see [The Soft Body Physics tab](#the-soft-body-physics-tab)).

## Folded knees and elbows

Where a limb folds onto itself, flesh presses against flesh. Bend a knee far enough for the calf to meet the back of the thigh — a kneel, a sit on the heels, a deep squat, a foot pulled up behind — and the two give way to each other where they meet, the thicker one more, and what is pressed out of the way comes out at the sides, so the calf and the thigh spread a little as real ones do. The same happens between the forearm and the upper arm at a folded elbow. Beside the line along which the two meet, each swells a little toward the other — a soft, rounded lip on either side of the crease, lit as one — which is what makes two bodies look pressed together rather than one passing into the other. The crease itself stays tight, with a soft shadow in it: the pressing is done in the middle of the contact, where it is hidden, and nothing is pushed apart beside it. (Right inside the crease the two skins still stand a little in each other, where it cannot be seen.)

How far they press and spread is yours to set, since figures differ: the Soft Body Physics tab's **Amount (%)** is 100 at the amount worked out for the figure's own shape. Lower, the two give way less, and the lips beside the crease and the spread at the sides are smaller — at 0 they pass through each other as if the switch were off. Higher, up to 200, the lips are rounder, the crease reads deeper and the flesh spreads further at the sides: a more pressed look, for a fuller figure or simply to taste. (The pressing itself is whole at 100; above it only the swelling grows, at half the dial's pace, so 200 is one and a half times the calibrated swell.)

It follows the joint continuously — nothing is pressed while the two are apart, the contact begins where they first touch (around a right angle at the knee, depending on the body) and deepens to the joint's limit — and it is the figure's own: a heavy thigh and a slim one are each worked out from their own shape when the figure is imported, for every rigged figure whatever file she came from, with whatever she wears that is skinned to the limb. It shows in every shading mode, casts the right shadow, and is in a render. As with the rest of the soft body, nothing of it is in the pose or a pose file.

What it covers is the fold of ONE joint: the calf against the thigh, the forearm against the upper arm. Contact between parts that several joints bring together — a heel against a buttock, a thigh against the belly, an arm against the chest — is not worked out as pressing flesh. While you pose, a heel or a shin stops at the buttock's skin and an arm at the chest's (see [Body against body](#body-against-body)), but neither gives way to the other; a thigh and the belly still pass through each other. And it is worked out for the joint's own bend: a thigh or a forearm twisted far while the joint is folded shifts the pressed patch a little off the contact.

## Hair

A character's long hair hangs from her head and moves with her. What lies on the skull — the hair over the crown, a short cut, a fringe — rides the head as it was modelled. Where a lock leaves the skull it hangs: in a bow it falls forward toward the floor, with her head tilted it hangs down beside it, lying on her side it hangs toward the floor, and lying on her back or face down it comes down onto the floor round her head and lies flat there. However far the head is bent — all the way back, forward or to the side — the hair past the skull falls until it hangs straight down or lies on her body: it keeps the shape it was styled in, hung from where the head holds it, and never stands out in the air with the head's tilt. And it falls **straight down**. A long lock is styled leaning — forward over her bust, out over a shoulder, back over her shoulder blades — because her body holds it there, and it keeps that lean only while her body is where it was when the hair was styled and her head is upright. Lean her forward or bow her, and the hair that no longer has her under it hangs plumb from her head, not at the angle it was draped at; stood back up, it lies as it was styled again. (A lock styled rising — a flick, a crest, hair gathered to a tie — is held by its styling and is not turned down.) (A lock left lying over the top of a bowed head may creep down it for a few seconds before it slips off.) Hair is light: it moves less than the head and more slowly, swings out a little when the head moves quickly and comes back into its hang without bouncing. It rests on her shoulders, her back and her chest — and on an arm brought up against it — instead of passing through them, and nothing of it goes under the floor. A lock moves along the path its cards take rather than every turn of them, and bends in one curve along its whole length, so a curly or wavy lock keeps its curls as they were modelled and flows, without sharp bends.

Hair is **rounded** as it is imported. Many hairstyles are modelled coarsely, a curl or a wave made of a few straight pieces, which shows as a row of steps where a lock turns. Each strip of hair is cut finer along its length where it turns, on a smooth curve through the points its artist placed. None of those points moves and nothing is added where a strip runs straight, so the style, its size and its texture are what they were; a curl is a curve.

Standing as she was imported, the hair stands exactly as it was styled: the pose decides how far it gives way to gravity, and a pose brought back brings the hair back. How firmly it keeps its style is the Soft Body Physics tab's **Style Hold (%)**: at 100 a styled cut keeps its shape on a figure standing as imported and falls into a natural hang when she bows, lies down or hangs upside down; lower, it gives way sooner, and at 0 it hangs limp from the head even standing, straight down whatever its style; higher, up to 200, it holds the shape it was styled in more firmly — and still hangs: no Style Hold keeps hair up against gravity (a low **Weight** does). With **Hair hangs and swings** off, the hair keeps the shape it was modelled in, rigid with the head.

Two more dials of the tab shape how it moves. **Weight (%)** is how heavy the hair is: at 100 it stands as styled when she stands as imported; heavier, up to 200, it droops below its style even standing and hangs lower in every pose; lighter, it keeps more of its style when she bows or lies down, tilts more with the head and goes more with it as it moves, and at 0 it keeps the shape it was styled in whatever the pose — tilted with the head, standing out from it when she bends it back or bows — moving with the head as if part of it. **Sway (%)** is how freely it swings: at 100 it lags a quick move of the head a little and settles into its new hang without swinging back — hair is light, and the air stops it the harder the faster it is flung, while what falls into a new hang falls at its own pace; less, it follows the head more closely, and at 0 it moves with the head and falls into its new hang without swinging past it; more, up to 200, it swings further and for longer. The swing comes from a drag: turning the head with a Transform dial, or with `B`, `S` or `T`, carries the hair with the head at once whatever the Sway, and the hair then falls into the hang of the new pose.

What counts as hair is a part of the character **named** as hair — hair, bangs or a fringe, a ponytail, pigtails, braids, a bun, a wig and the like; eyelashes, eyebrows and a beard are not — and **made of cards**, the strips of hair texture most characters' hair is made of. A hairdo modelled as one solid shape rides the head as its file has it. It works for characters from FBX, glTF and GLB, VRM and USD files whose hair is part of the character. A **VRM** avatar's hair is read from its own **spring bones** instead: the chains of bones the avatar's artist hung each lock from — a ponytail, twin tails, bangs. Each chain that hangs from the head is a lock of its own, and the hair follows it by the weights the file gave its bones, whatever the hair is made of; a chain shorter than 8 cm, a bang or a short tuft, rides the head. Chains that do not hang from the head, a skirt's or a ribbon's at the waist, ride their bones as before. A figure from a preset (`.duf`) gets her hair from a **hair preset** of its own, fitted onto her by importing it (see [Fitting hair onto a figure](importing.md#fitting-hair-onto-a-figure)): an object of its own, attached to her and posed by her skeleton, which you can select to change its materials. Every card of a hair fitted that way is hair, whatever its parts are called, and a part of it that is no cards — a cap the hair is fitted onto — moves exactly as her skin under it does, so her scalp never shows through it.

**Braids hang as ropes.** A braid — a plait, a twist, a dreadlock, a rope of hair — is hair bound into one body, and it is kept as one: it hangs from where it leaves the head, swings, and lies on her shoulders, chest and back as she is posed, without coming apart. It rests on her at its own thickness — a thick plait lies on her skin at its surface — slides over her where loose hair clings, and does not fold sharply. In a fitted hairstyle a braid is told two ways: by a chain of the hairstyle's own bones running down a thin tube of hair, or by its shape — a round, slender piece, a string of such pieces end to end, or strands wound round each other, 15 cm long or more. What sits on a braid goes with it: beads, rings and hair ties, the tuft at its end, flyaway strands beside it. Braids that lie on the scalp — cornrows — ride the head, and each hangs from where it leaves the scalp; a scarf, a wrap or a braided crown rides the head whole.

The hair is no part of the pose: a pose file, Undo, Reset Pose or opening a project puts it at rest for the pose it brings, and a pose file does not record where it hangs. Hair that has come to rest is left where it lies when the pose that arrives moves neither her head nor anything the hair lies on — undoing a finger's curl does not stir it. It shows in every shading mode and in a render, as the viewport shows it.

Worth knowing:

- Locks are kept out of the body and the floor, not out of each other: in a deep bow or lying down, two locks can pass through each other. Braids likewise.
- A braid shorter than 15 cm rides the head or its lock, and a braid modelled as flat strips with no bones of its own is read as ordinary locks. A bead or a tie rides a braid when it sits within 5 cm of it.
- A lock is a handful of strips that lie together, and it moves as one. Long hair's locks are told apart along their whole hang, so hair that parts at the shoulders, some in front and some behind, falls on its own side of them.
- The hair gives way to the body, never the body to the hair: a hand laid on top of the head rests on the scalp, through the hair that lies there.
- Once the hair has nearly stopped it is held still, so a pose at rest does not creep.

## The Soft Body Physics tab

The side panel's **Soft Body Physics** tab holds the controls, remembered between sessions:

- **Enable soft body physics** — the master switch. Off, every figure keeps the breasts, the buttocks and the thighs as sculpted, a folded knee or elbow passes through itself, and the hair keeps the shape it was modelled in.
- **Breasts** — their own switch and four dials. **Softness (%)** scales everything the breasts do, the hang in a pose, the bounce and how far they give to a limb alike: 100 is the calibrated amount for the figure's own bust, 0 holds them as sculpted, 200 doubles it. (The breast dials' 100 % was re-set in 0.5.1, by eye on a full bust. The tab starts at 100 again, whatever it was set to in an earlier version.) **Bounce (%)** scales only how much a quick move or a landing sets them bouncing, on top of the softness: 0 leaves just the hang of the pose. **Squish (%)** sets how much a breast changes shape and dents under an arm, a hand or a leg (see [Soft breasts](#soft-breasts)): 100 is the calibrated amount for the breast's size, 0 moves the breast as one piece with no change of shape and no dent, and up to 200 lets a limb further in, swells the breast more beside it and dents it deeper. **Weight (%)** sets how far the breasts settle under their own weight beyond the sculpted shape (see [Soft breasts](#soft-breasts)): 100 is a little — about 9 mm down the chest standing on an average bust, the fuller the breast the more — 0 keeps the shape the figure was sculpted in, 200 doubles it.
- **Buttocks** — their own switch and a **Softness (%)** dial for how far they jiggle.
- **Thighs** — **Thighs jiggle with movement**, their own switch, and a **Softness (%)** dial for how far: 100 is the calibrated amount, 0 holds them still, 200 doubles it.
- **Knees and Elbows** — **Flesh presses together where a limb folds**: the switch for the contact at folded knees and elbows (see [Folded knees and elbows](#folded-knees-and-elbows)). Off, the calf and the thigh, and the forearm and the upper arm, pass through each other as they did. **Amount (%)** sets how far the flesh presses and swells there: 100 is the calibrated amount for the figure's own shape, less suits a lean figure, more — up to 200 — gives rounder lips beside the crease and more flesh at the sides.
- **Hair** — **Hair hangs and swings**, the switch for the hair (see [Hair](#hair)); **Style Hold (%)**, how firmly it keeps the shape it was styled in: 100 stands as modelled and hangs naturally in other poses, 0 hangs limp from the head, up to 200 holds the styled shape firmly (it still hangs); **Weight (%)**, how heavy it is: 0 keeps its style whatever the pose, tilted with the head, and moves it with the head, up to 200 droops it even standing; and **Sway (%)**, how freely it swings: 0 moves with the head, up to 200 swings further and for longer.
- **Restore Defaults** — everything back to the calibrated amounts, all on.

Every change applies to the figures in the scene at once. Nothing here is written into the pose or a pose file.

## Tips

- Orbit to a **side view** (`3`) before pushing a figure down onto the floor or forward onto her hands — you can see the depth, and the drag plane is the one you want.
- To move a whole figure, drag the hips: they walk her across the floor. To move her without changing her pose, [Ctrl + drag the hips](#moving-the-whole-figure-ctrl--drag-the-hips).
- If a drag does not go where you expect, look at where the feet are: a planted foot is an anchor, and a pull the body cannot follow without stepping ends in a lean. Take the hips there instead, or lift a foot first.
- A figure left kneeling, sitting or lying starts the next drag from that pose — pull the hips or the chest up to get her up again (a kneeler's feet roll back onto their toes as she rises, and her knees come up with them).
- Reset Pose is always one step away when a pose gets away from you.
