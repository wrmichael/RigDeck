// RigDeck case for the Waveshare ESP32-P4-WIFI6-Touch-LCD-7B, loaded from the back: a case body (front lip and walls) whose lip holds
// the screen's glass, the screen put in from behind, and a back cover that snaps on (no screws), with a battery door.
// The power switch is worked by a slider in the USB wall, RESET by a push button in the opposite wall.
//
// The footprint, the screw-post positions and the port openings come from the deep back shell in
// ../esp32-p4-7b-deep-shell-power (a remix of Bruce's "Deep Back Shell for Waveshare ESP32-P4-WIFI6-Touch-LCD-7B
// (RigDeck)", Printables 1941809, CC BY 4.0), which fits the board; this case is CC BY 4.0 as well.
//
// Coordinates: x, y as in that shell; z = 0 at the front face (screen side), growing toward the back. That turns
// z around without turning x or y, which is a mirror image of the shell: every part is therefore mirrored across
// the case's middle (y) at the end (fixm below), which makes it the shell turned over. (The first version,
// 2026-12-26, was not: Bruce's print had the ports and the card slot on the wrong side, 2026-12-27.)
// Values marked GUESS are not measured: print the test pieces first (part = "test_usb_end", "test_corner").

use <Audiowide-Regular.ttf>   // font file next to this file (OFL)
callsign = "AC9HP";    // engraved 0.6 mm into the cover's outer face ("" = none)
call_h = 9;
call_w = 50;
aw_chars = "ABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789/-";
aw_w = [11.25, 10.88, 10.12, 11.0, 10.25, 9.88, 11.12, 11.38, 3.62, 9.88, 11.0, 9.88, 12.88, 11.38, 11.62, 11.0, 11.62,
        11.12, 10.62, 9.88, 11.25, 10.75, 13.62, 10.75, 10.62, 9.75, 12.5, 4.75, 10.25, 9.75, 10.5, 10.25, 10.12, 8.75,
        10.12, 10.12, 7.12, 7.75];
function aw_one(c) = let(k = search(c, aw_chars)) (len(k) > 0 && is_num(k[0])) ? aw_w[k[0]] : 13.6;
function aw_width(s, i = 0) = i >= len(s) ? 0 : aw_one(s[i]) + aw_width(s, i + 1);
part = "body";         // "body" (the case body: front lip and walls; "frame" works too), "cover", "door", "slider", "cover_set" (cover + door + slider, one plate), "fit_check", "test_batt" (the battery box alone),
                       // "test_usb_end" (frame's USB end: ports, slider track), "test_corner" (a front corner: glass fit),
                       // "in_place" (assembled, to look at)
fit_cut = true;        // part "fit_check": cut through the slider (false = the whole case)

// ---------------- from the deep back shell (fits the board) ----------------
ox0 = -90.8; ox1 = 84.2; oy0 = -35.2; oy1 = 76.8;           // outer footprint, 175 x 112
glass = [-85.8, -26.2, 79.2, 73.8];                          // the screen's glass, with clearance (the shell's recess, 165 x 100)
posts = [[-80.8, -21.2], [-80.8, 67.8], [75.2, -20.2], [75.2, 68.8]];   // the module's mounting points
module_back = 16.2;    // glass front to the mounting points (the shell: rim 40, post tops 23.8)
batt = [25, -4, 65, 63];       // battery pocket inside (LP103665, 65 x 36 x 10)
// the battery box (Wayne, 2026-12-29): the pocket's walls 8 mm taller than before (6), and bars across their front ends,
// so the battery cannot drop onto the back of the display. Open between the bars.
batt_h = 6 + 8;                // the walls, from the cover's inner face toward the display
batt_bar_t = 2;                // the bars' thickness, inside batt_h
batt_bar_w = 8;
batt_bars = [6, 29.5, 53];     // the bars' centers (y)
batt_slot = [38, 52];          // wire slot (x) through the -y wall, its whole height, open at the front: the battery's wires
                               // and plug pass through it to the board's battery connector; the door's latch is in it too
spk  = [-76, -14, 24, 31];     // speaker pocket inside (45100, 100 x 45 x ~21)
// heights in the shell were measured from its back (rim = glass front = 40); here: z = front_t + (40 - z_shell)
function zs(z_shell) = front_t + 40 - z_shell;

// ---------------- this case ----------------
front_t  = 1.6;        // front lip thickness
lip      = 3.0;        // GUESS: how far the lip reaches over the glass's edge (the black border is about 4.9 mm at the
                       // ends and 6.4 mm at the long sides if the picture is centred: Waveshare gives 164.28 x 99.17
                       // outline, 154.58 x 86.42 active area)
glass_t  = 3.0;        // depth of the glass's pocket behind the lip (the shell's recess)
wall     = 2.0;
corner_r = 7;
depth    = 41.6;       // front face to the cover's outer face (as the deep shell: 40 behind the glass front)
cover_t  = 2.0;
FD       = depth - cover_t;   // the frame's walls end here; the cover sits on them
// snap (as the NANO case, which works when printed)
snap_z = 2.0; snap_d = 0.6; tab_t = 1.4; tab_l = 20; tab_h = snap_z + 1.6; fit = 0.25;
tabs = [[-55, 0], [45, 0], [-55, 1], [45, 1], [20, 2], [20, 3]];   // [position along the wall, wall: 0 -y, 1 +y, 2 -x, 3 +x]
// ports (from the shell)
usbA = [14.8, 67.8, 7, 15];    // +X wall: y0, y1, top and bottom below the glass front
usbA_step = [20, 2];           // the first 20 mm of the slot 2 mm deeper
sd_x = -2;                     // +Y wall: microSD slot centre x (20 x 10 mm)
sd_z = [zs(31.5), zs(21.5)];
// BOOT and RESET push buttons, -X wall: 4.39 and 9.07 mm from the board's top edge (Waveshare drawing; the board's
// edge is 4 mm past the mounting holes, y -25.2). Height as the deep shell's reset hole (12.5 mm behind the glass front).
board_top = -25.2;
// Bruce measured his print (2026-12-28) from the case's outside top edge: RESET 14.1 mm (should be 21.7), BOOT 18.9
// (should be 30.7): moved by those differences (+7.6, +11.8). They are 9 mm apart, not 4.68 as from the drawing.
buttons = [[board_top + 4.39 + 7.6, zs(27.5)], [board_top + 9.07 + 11.8, zs(27.5)]];   // [y, z]: RESET, BOOT
btn_w = 3.6;           // each button's tongue width
btn_slot = 0.55;
btn_reach = 1.5 + 3.75;  // wall's inner face to the button's top (1.5 was a guess; Bruce's print, 2026-12-28: 3.75 mm longer)
// power switch slider, +X wall (as the deep shell; its height and the lever are GUESSES there too)
// Bruce (2026-12-28): the switch's centre should be 24.6 mm from the outside top edge, was 21.5: +3.1
pwr_y = -14 + 3.1; pwr_z = zs(29);
sw_travel = 3; sw_reach = 4; sw_lever = [1.6, 2.0]; stem = [4, 3]; plate = [16, 11, 1.6];
fork_h = 2.75;         // the fork's prongs (on the inside, round the switch lever): Bruce, 2026-12-28: 2.75 long, were 4.1
// battery door
door_step = 2.0;       // the door overlaps the opening by this all round, in a 1 mm step
door_rim = 4;          // solid border round the door's step, no vent holes in it (Bruce's print: the opening cut
                       // through the vents, 2026-12-27)
door_keep = [batt[0] - door_step - door_rim, batt[1] - door_step - door_rim, batt[2] + door_step + door_rim, batt[3] + door_step + door_rim];
$fn = 48;

// ---------------- helpers ----------------
module rrect(x0, y0, x1, y1, r) { hull() for (x = [x0 + r, x1 - r]) for (y = [y0 + r, y1 - r]) translate([x, y]) circle(r); }
module rprism(x0, y0, x1, y1, r, z0, z1) { translate([0, 0, z0]) linear_extrude(z1 - z0) rrect(x0, y0, x1, y1, r); }
module xhole(x, y0, y1, z0, z1, r) {       // through an X-facing wall, x .. x + 10
    translate([x, 0, 0]) rotate([0, 90, 0]) linear_extrude(10) hull() for (yy = [y0 + r, y1 - r]) for (zz = [z0 + r, z1 - r]) translate([-zz, yy]) circle(r);
}
module yhole(y, x0, x1, z0, z1, r) {       // through a Y-facing wall, y .. y + 10
    translate([0, y, 0]) rotate([-90, 0, 0]) linear_extrude(10) hull() for (xx = [x0 + r, x1 - r]) for (zz = [z0 + r, z1 - r]) translate([xx, -zz]) circle(r);
}
// whole hex holes only: none whose centre is in the keep-out box ex0..ey1, nor (with their 2.6 mm radius) reaching into
// the battery door's border (door_keep)
module hexgrid(x0, y0, x1, y1, z0, h, ex0 = 999, ey0 = 999, ex1 = -999, ey1 = -999) {
    k = door_keep;
    for (row = [0 : floor((y1 - y0) / 5.4)]) for (col = [0 : floor((x1 - x0) / 6.2)]) {
        x = x0 + col * 6.2 + (row % 2) * 3.1; y = y0 + row * 5.4;
        if (x < x1 && !(x > ex0 && x < ex1 && y > ey0 && y < ey1) && !(x > k[0] - 2.6 && x < k[2] + 2.6 && y > k[1] - 2.6 && y < k[3] + 2.6))
            translate([x, y, z0]) cylinder(h = h, r = 2.6, $fn = 6);
    }
}
module ribs(r, w, z1, z0) {                // low walls round a pocket, from the cover's inner face z0 toward the front to z1
    for (b = [[r[0] - w, r[1] - w, r[2] + w, r[1]], [r[0] - w, r[3], r[2] + w, r[3] + w], [r[0] - w, r[1], r[0], r[3]], [r[2], r[1], r[2] + w, r[3]]])
        translate([b[0], b[1], z1]) cube([b[2] - b[0], b[3] - b[1], z0 - z1 + 0.5]);
}
// a tab's place: wall w, position p along it -> [x, y] of the tab's centre on the wall's inner face, direction out
function tab_at(t) = t[1] == 0 ? [t[0], oy0 + wall] : t[1] == 1 ? [t[0], oy1 - wall] : t[1] == 2 ? [ox0 + wall, t[0]] : [ox1 - wall, t[0]];

// ---------------- case body (the front frame) ----------------
module frame() {
    difference() {
        union() {
            difference() {
                rprism(ox0, oy0, ox1, oy1, corner_r, 0, FD);
                // window, glass pocket, the space behind
                rprism(glass[0] + lip, glass[1] + lip, glass[2] - lip, glass[3] - lip, 2, -1, front_t + 0.01);
                rprism(glass[0], glass[1], glass[2], glass[3], 1, front_t, front_t + glass_t + 0.01);
                rprism(ox0 + wall, oy0 + wall, ox1 - wall, oy1 - wall, corner_r - wall, front_t + glass_t, FD + 1);
                // +X wall: USB-A / USB-C slot (deeper for its first 20 mm), power slider slot
                xhole(ox1 - 5, usbA[0], usbA[1], front_t + usbA[2], front_t + usbA[3], 2);
                xhole(ox1 - 5, usbA[0], usbA[0] + usbA_step[0], front_t + usbA[2], front_t + usbA[3] + usbA_step[1], 1.5);
                xhole(ox1 - 5, pwr_y - (stem[0] + sw_travel) / 2 - 0.3, pwr_y + (stem[0] + sw_travel) / 2 + 0.3,
                      pwr_z - stem[1] / 2 - 0.3, pwr_z + stem[1] / 2 + 0.3, 1);
                // +Y wall: microSD slot, vent slots clear of it
                yhole(oy1 - 5, sd_x - 10, sd_x + 10, sd_z[0], sd_z[1], 1.5);
                for (x = [-80 : 4.1 : 76]) if (x + 2.7 < sd_x - 15 || x > sd_x + 15)
                    translate([x, oy1 - 5, front_t + 6]) cube([2.7, 10, 10]);
                // -X wall: the push buttons are tongues cut free on three sides (a U-shaped slot), hinged at the back
                // (8 mm long, joined to the wall toward the back)
                for (b = buttons) translate([ox0 - 1, b[0], b[1]]) difference() {
                    translate([0, -btn_w / 2 - btn_slot, -2.5 - btn_slot]) cube([wall + 2, btn_w + 2 * btn_slot, 8 + btn_slot]);
                    translate([-1, -btn_w / 2, -2.5]) cube([wall + 4, btn_w, 8 + 1]);
                }
                // snap grooves inside the walls
                for (t = tabs) { p = tab_at(t);
                    if (t[1] < 2) translate([p[0] - tab_l / 2 - 1, t[1] == 0 ? p[1] - snap_d : p[1] - 0.01, FD - snap_z - 0.6]) cube([tab_l + 2, snap_d + 0.01, 1.2]);
                    else translate([t[1] == 2 ? p[0] - snap_d : p[0] - 0.01, p[1] - tab_l / 2 - 1, FD - snap_z - 0.6]) cube([snap_d + 0.01, tab_l + 2, 1.2]);
                }
            }
            // the push buttons' nubs, reaching in to the board's buttons
            for (b = buttons) translate([ox0 + wall - 0.01, b[0] - 1.3, b[1] - 1.5]) cube([btn_reach + 0.01, 2.6, 3]);
            // the slider's track on the inside of the +X wall: two rails, open at both ends, each with a sloped lip
            // 0.8 mm over the plate's edge. The plate is pressed straight in toward the wall (knob into its slot): its
            // edges ride up the slopes and the lips snap over them. (Wayne's first print had square 1.5 mm lips:
            // the plate could not get in.) Up and down the knob in its slot holds the plate; the lips only keep it
            // against the wall.
            for (sgn = [-1, 1]) {
                xi = ox1 - wall; L = plate[0] + sw_travel + 6; g = plate[2] + 0.4; hz = plate[1] / 2 + 0.3; lip = 0.8;
                translate([xi - g - 1.4, pwr_y - L / 2, sgn > 0 ? pwr_z + hz : pwr_z - hz - 2]) cube([g + 1.4 + 0.01, L, 2]);
                hull() {
                    translate([xi - g - 0.2, pwr_y - L / 2, sgn > 0 ? pwr_z + hz - lip : pwr_z - hz]) cube([0.2, L, lip + 0.01]);
                    translate([xi - g - 1.4, pwr_y - L / 2, sgn > 0 ? pwr_z + hz - 0.01 : pwr_z - hz]) cube([0.2, L, 0.02]);
                }
            }
        }
    }
}

// ---------------- back cover (modelled in place: plate from FD to depth) ----------------
module door_opening(z0, z1, grow) { rprism(batt[0] - grow, batt[1] - grow, batt[2] + grow, batt[3] + grow, 2, z0, z1); }
module cover() {
    for (y = batt_bars) translate([batt[0] - 1, y - batt_bar_w / 2, FD - batt_h]) cube([batt[2] - batt[0] + 2, batt_bar_w, batt_bar_t]);
    difference() {
        union() {
            rprism(ox0, oy0, ox1, oy1, corner_r, FD, depth);
            // tabs with a bead on the outside, toward the front
            for (t = tabs) { p = tab_at(t);
                if (t[1] < 2) {
                    y0 = t[1] == 0 ? p[1] + fit : p[1] - fit - tab_t;
                    translate([p[0] - tab_l / 2, y0, FD - tab_h]) cube([tab_l, tab_t, tab_h + 0.01]);
                    translate([p[0] - tab_l / 2 + 1, t[1] == 0 ? p[1] + fit - snap_d : p[1] - fit, FD - snap_z - 0.5]) cube([tab_l - 2, snap_d, 1.0]);
                } else {
                    x0 = t[1] == 2 ? p[0] + fit : p[0] - fit - tab_t;
                    translate([x0, p[1] - tab_l / 2, FD - tab_h]) cube([tab_t, tab_l, tab_h + 0.01]);
                    translate([t[1] == 2 ? p[0] + fit - snap_d : p[0] - fit, p[1] - tab_l / 2 + 1, FD - snap_z - 0.5]) cube([snap_d, tab_l - 2, 1.0]);
                }
            }
            // posts that press the screen module forward at its mounting points (a screw can still go through)
            // (their 18 mm foot is cut off 0.25 mm inside the frame's walls: whole, it reached 1-3 mm into them and the
            // cover could not go on: Bruce's print, 2026-12-27)
            intersection() {
                for (p = posts) translate([p[0], p[1], front_t + module_back]) {
                    cylinder(h = FD - front_t - module_back + 0.01, d = 12);
                    translate([0, 0, FD - front_t - module_back - 4]) cylinder(h = 4.01, d1 = 12, d2 = 18);
                }
                rprism(ox0 + wall + fit, oy0 + wall + fit, ox1 - wall - fit, oy1 - wall - fit, corner_r - wall - fit, 0, depth);
            }
            ribs(spk, 2, FD - 8, FD);      // speaker pocket (the speaker's face on the cover, the grille behind it)
            ribs(batt, 2, FD - batt_h, FD);     // battery box, under the door (its bars: below, after the door's opening is cut)
        }
        for (p = posts) translate([p[0], p[1], 0]) { cylinder(h = depth + 1, d = 3.0); translate([0, 0, depth - 18]) cylinder(h = 19, d = 6.5); }
        // a notch in the post by the power switch, 0.5 mm clear of the slider's track: its foot came down 2.6 mm onto the
        // track's upper rail and the slider plate (Bruce, 2026-12-28)
        let(xi = ox1 - wall, g = plate[2] + 0.4, L = plate[0] + sw_travel + 6, hz = plate[1] / 2 + 0.3)
            translate([xi - g - 1.4 - 0.5, pwr_y - L / 2 - 0.5, -1]) cube([g + 1.4 + 0.5 + wall, L + 1, pwr_z + hz + 2 + 0.5 + 1]);
        hexgrid(spk[0] + 3, spk[1] + 3, spk[2] - 3, spk[3] - 3, FD - 1, cover_t + 2);              // speaker grille
        hexgrid(ox0 + 8, 49, ox1 - 8, 61, FD - 1, cover_t + 2, -13.3, 42, 6.7, 69);               // vent band, clear of the keyhole
        // vents below the speaker, clear of the callsign (it is cut there; before 2026-12-27 they ran through it)
        hexgrid(-70, -30, 18, -20, FD - 1, cover_t + 2, callsign != "" ? (spk[0] + spk[2]) / 2 - call_w / 2 - 5 : 999, -34,
                callsign != "" ? (spk[0] + spk[2]) / 2 + call_w / 2 + 5 : -999, -20);
        // keyhole (wall mount), with a slot both ways: the screen can be turned (Settings, Orientation), so the case
        // hangs either edge up (Wayne, 2026-12-27)
        translate([-3.3, 50, FD - 1]) cylinder(h = cover_t + 2, d = 12);
        translate([-3.3 - 2.75, 50, FD - 1]) cube([5.5, 16.6, cover_t + 2]);
        translate([-3.3 - 2.75, 50 - 16, FD - 1]) cube([5.5, 16, cover_t + 2]);
        // battery door: the opening, a 1 mm step round it for the door, a slot at the +y end for the door's tongue
        door_opening(FD - batt_h - 1, depth + 1, 0);
        door_opening(depth - 1, depth + 1, door_step);
        translate([(batt[0] + batt[2]) / 2 - 8, batt[3] - 0.01, FD - 1.2]) cube([16, 1.6, 1.21]);
        // the callsign twice, one along each long edge and turned to it, so one reads upright whichever edge is up
        // (mirrored here because of fixm, to read right on the finished case)
        if (callsign != "") for (c = [[(spk[0] + spk[2]) / 2, -27, 0], [-32, 69.5, 180]]) translate([c[0], c[1], depth - 0.6])
            rotate([0, 0, c[2]]) mirror([0, 1, 0]) linear_extrude(0.7)
                text(callsign, size = min(call_h, call_w * 10 / max(1, aw_width(callsign))), font = "Audiowide", halign = "center", valign = "center");
        // wire notches in the pocket ribs, toward the board's speaker and battery connectors (-y side)
        translate([-54, spk[1] - 2.1, FD - 6.1]) cube([4, 2.2, 6.2]);
        translate([batt_slot[0], batt[1] - 2.1, FD - batt_h - 1]) cube([batt_slot[1] - batt_slot[0], 2.2, batt_h + 1]);
    }
}

// the battery door, modelled in place (in the cover's step): a plate, a tongue at the +y end that goes under the cover,
// and a latch at the -y end that clicks under the opening's edge; a finger notch to lift it
module door() {
    g = 0.2;
    difference() {
        door_opening(depth - 1, depth, door_step - g);
        translate([(batt[0] + batt[2]) / 2 - 6, batt[1] - door_step + g - 0.01, depth - 0.6]) cube([12, 3, 1]);   // finger notch
    }
    // tongue: down through the opening at the +y end, then under the cover into its slot
    translate([(batt[0] + batt[2]) / 2 - 7.5, batt[3] - 1.2 - g, FD - 1]) cube([15, 1.2, depth - 1 - FD + 1.01]);
    translate([(batt[0] + batt[2]) / 2 - 7.5, batt[3] - 1.2 - g, FD - 1]) cube([15, 1.2 + 1.4, 0.9]);
    // latch: a tab that flexes, with a bead under the opening's edge at the -y end
    translate([(batt[0] + batt[2]) / 2 - 6, batt[1] + g, FD - 2.5]) cube([12, 1.2, depth - 1 - FD + 2.51]);
    translate([(batt[0] + batt[2]) / 2 - 5, batt[1] + g - 0.6, FD - 1.4]) cube([10, 0.61, 1.0]);
}

module slider() {
    g = sw_lever[0] + 0.4;
    translate([-plate[0] / 2, -plate[1] / 2, 0]) cube([plate[0], plate[1], plate[2]]);
    translate([-stem[0] / 2, -stem[1] / 2, -(wall + 1.5)]) cube([stem[0], stem[1], wall + 1.5]);
    for (i = [-1, 0, 1]) translate([i * 1.3 - 0.3, -stem[1] / 2 - 0.01, -(wall + 1.9)]) cube([0.6, stem[1] + 0.02, 0.5]);
    for (sgn = [-1, 1]) translate([sgn > 0 ? g / 2 : -g / 2 - 1.6, -(sw_lever[1] + 2) / 2, plate[2]]) cube([1.6, sw_lever[1] + 2, fork_h]);
}

// the mirror that makes this the shell turned over (see Coordinates at the top); the door, a part of its own, is
// mirrored across its own middle (the same shape, kept where the plates below expect it)
module fixm() translate([0, oy0 + oy1, 0]) mirror([0, 1, 0]) children();
module door_m() translate([0, batt[1] + batt[3], 0]) mirror([0, 1, 0]) door();

// print orientation: the frame on its front face; the cover and door on their outer faces
module cover_print() translate([0, oy0 + oy1, depth]) rotate([180, 0, 0]) fixm() cover();
module door_print() translate([0, 0, depth]) rotate([180, 0, 0]) door_m();

if (part == "body" || part == "frame") fixm() frame();
else if (part == "cover") cover_print();
else if (part == "door") translate([0, batt[1] + batt[3], 0]) door_print();
else if (part == "slider") translate([0, 0, plate[1] / 2]) rotate([90, 0, 0]) slider();
else if (part == "cover_set") {
    cover_print();
    translate([0, oy1 + 8 + (batt[2] - batt[0]) / 2 + door_step, 0]) rotate([0, 0, 90])
        translate([-(batt[0] + batt[2]) / 2, (batt[1] + batt[3]) / 2, 0]) door_print();   // beside the cover, turned
    translate([0, oy0 - 12, plate[1] / 2]) rotate([90, 0, 0]) slider();
}
else if (part == "test_usb_end") intersection() { fixm() frame(); translate([ox1 - 16, oy0 - 1, -1]) cube([17, oy1 - oy0 + 2, FD + 2]); }
else if (part == "test_corner") intersection() { fixm() frame(); translate([ox0 - 1, oy0 - 1, -1]) cube([30, 30, 12]); }
else if (part == "test_batt") intersection() { cover_print(); translate([batt[0] - 6, batt[1] - 6, -1]) cube([batt[2] - batt[0] + 12, batt[3] - batt[1] + 12, 30]); }
else if (part == "in_place") fixm() { frame(); %cover(); %door(); }
// fit check (F5 in OpenSCAD): the body, cover, door and the slider in its track, in color; fit_cut cuts it through
// the slider, so the gaps round the track, the posts and the switch can be seen from the side
else if (part == "fit_check") fixm() intersection() {
    union() {
        color("gold") frame();
        color("steelblue", 0.8) cover();
        color("seagreen", 0.8) door();
        color("red") multmatrix([[0, 0, -1, ox1 - wall], [1, 0, 0, pwr_y], [0, 1, 0, pwr_z], [0, 0, 0, 1]]) slider();
    }
    if (fit_cut) translate([ox0 - 5, oy0 - 5, -5]) cube([ox1 - ox0 + 10, pwr_y - oy0 + 5, depth + 10]);
    else translate([ox0 - 5, oy0 - 5, -5]) cube([ox1 - ox0 + 10, oy1 - oy0 + 10, depth + 10]);
}
