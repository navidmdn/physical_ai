// =====================================================================
//  TILT CAR v1  —  phone-tilt controlled ESP32-CAM car
//  Parametric OpenSCAD model. Units: mm.
//
//  Coordinate system:  X = forward,  Y = left,  Z = up,  ground = Z 0
//                      X 0 = rear axle (TT motor shafts)
//
//  Layout (2 decks):
//    LOWER deck (chassis) : 2x TT motors on inner walls, front ball caster,
//                           perfboard tray (DRV8833 + caps), USB power adapter
//    UPPER deck (deck)    : power bank strapped on top, ESP32-CAM mast at front
//
//  Render one part:   set `part` below, or from the CLI:
//     openscad -D 'part="chassis"' -o chassis.stl tilt_car.scad
// =====================================================================

part = "assembly"; // [assembly, assembly_open, chassis, deck, caster_ring, caster_ball, cam_mount, fit_test]

// ---------------------------------------------------------------------
//  MEASURE YOUR PARTS AND EDIT THESE
// ---------------------------------------------------------------------
wheel_d    = 63.5;   // tyre outer diameter (measured 2.5")
wheel_w    = 26;     // tyre width (preview only)
wheel_gap  = 3;      // gearbox face -> wheel inner face (preview only)

bat_d      = 25.4;   // cylindrical power bank diameter (measured 1")
bat_l      = 109.2;  // power bank length (measured 4.3"), USB port on one end
bat_clear  = 0.8;    // radial clearance in the cradle
pcb        = [33, 33];       // small perfboard (measured 1.3" x 1.3"); two sit on the deck
ball_d     = 20;     // caster ball: 20 = printed ball. A 16 mm marble works: set 16

// TT 1:48 gear motor (Adafruit 3777 drawing / Yarick-Workshop TT library)
gb_h       = 22.5;   // gearbox height
gb_t       = 18.7;   // gearbox thickness (along the axle)
gb_front   = 11.0;   // gearbox rounded tip -> shaft centre
gb_len     = 37;     // gearbox length from tip
mot_len    = 65;     // tip -> end of motor can
hole_off   = 31.1;   // tip -> mounting-hole pair
hole_sp    = 17.5;   // spacing of the two M3 mounting holes
pin_off    = 22.2;   // tip -> small locating pin on one face
shaft_d    = 5.5;
shaft_stub = 7.65;   // shaft length sticking out of each face
can_d      = 20;     // motor can diameter (130-size motor)
can_flat   = 15;

// ---------------------------------------------------------------------
//  DESIGN PARAMETERS
// ---------------------------------------------------------------------
mot_in     = 30;     // Y of motor inner face (= motor-wall outer face)
wall_t     = 5;
nut_af     = 6.0;    // M3 nut across flats (5.5) + clearance
nut_depth  = 2.8;    // nut pocket depth (M3 nut is 2.4 thick)
body_w     = 90;     // chassis & deck width
x_rear     = -22;
x_front    = 136;
r_rear     = 8;
r_front    = 26;
floor_t    = 3;
deck_t     = 3;
caster_x   = 116;
self_tap   = 2.8;    // hole for M3 screw to self-tap into plastic
m3_clear   = 3.4;

// derived heights
az         = wheel_d / 2;               // axle height
floor_top  = az - gb_h/2 - 5;
floor_bot  = floor_top - floor_t;       // ground clearance
deck_bot   = az + gb_h/2 + 2.5;
deck_top   = deck_bot + deck_t;

mx0        = -gb_front;                 // X of gearbox tip (tip points to the rear)
hole_x     = mx0 + hole_off;
pin_x      = mx0 + pin_off;

// deck posts [x, y]  (mirrored to -y)
posts      = [[-10, 24.5], [40, 24.5], [64, 40], [115, 36]];

// power bank in the lower deck: lies along X between the motor walls,
// USB end at the rear, slides in/out from the back
bat_x0     = x_rear + 4;                // X of the USB end
bat_x1     = bat_x0 + bat_l;            // X of the closed end
bat_zc     = floor_top + 2 + bat_d/2;   // axis height (2 mm above floor on saddles)
bat_saddles = [8, 72];                  // X of the two cradle saddles

// perfboard trays on the deck [x_start, y_centre]
pcb_trays  = [[72, 20], [72, -20]];

// caster
c_zc       = ball_d / 2;
c_R        = ball_d / 2 + 0.4;
c_zb       = c_zc - 0.6 * ball_d / 2;   // bottom of retainer ring
c_screw    = 15;                        // retainer screws at caster_x +/- this

// camera mount (local coords: X back->front, base on Z 0)
cam_x      = x_front - 19.6;            // global X offset of mount (front face ~3 mm behind the nose)
cam_pcb_w  = 27;                        // ESP32-CAM width
cam_back_lip = 1.0;                     // how far the rear lip overlaps the PCB back
cam_slot   = 2.6;                       // PCB 1.6 + solder bumps
cam_H      = 39;
cam_screw_y = 22.5;                     // camera-mount screws at Y +/- this

$fn = 64;
eps = 0.01;

// ---------------------------------------------------------------------
module ym() { children(); mirror([0,1,0]) children(); }

module outline2d(w = body_w) {
    hull() for (s = [-1, 1]) {
        translate([x_rear + r_rear,   s*(w/2 - r_rear)])  circle(r_rear);
        translate([x_front - r_front, s*(w/2 - r_front)]) circle(r_front);
    }
}

// axis-aligned box between two opposite corners (any order)
module box(a, b) {
    translate([min(a[0], b[0]), min(a[1], b[1]), min(a[2], b[2])])
        cube([abs(b[0] - a[0]), abs(b[1] - a[1]), abs(b[2] - a[2])]);
}

module slot(x, y, lx, ly, z0 = -50, h = 200) {
    translate([x - lx/2, y - ly/2, z0]) cube([lx, ly, h]);
}

// =====================================================================
//  CHASSIS (lower deck)
// =====================================================================
module motor_wall() {
    translate([-16, mot_in - wall_t, floor_top - eps])
        cube([64, wall_t, deck_bot - floor_top + eps]);
}

module wall_holes() {
    y0 = mot_in - wall_t - 1;
    // inner shaft stub clearance
    translate([0, y0, az]) rotate([-90,0,0]) cylinder(d = 9, h = wall_t + 2);
    // two M3 motor bolts
    for (dz = [-hole_sp/2, hole_sp/2])
        translate([hole_x, y0, az + dz]) rotate([-90,0,0]) cylinder(d = m3_clear, h = wall_t + 2, $fn = 24);
    // captive nut pockets on the inner face (bolts go in from the wheel side)
    for (dz = [-hole_sp/2, hole_sp/2])
        translate([hole_x, mot_in - wall_t - eps, az + dz]) rotate([-90,0,0]) rotate([0,0,30])
            cylinder(d = nut_af / cos(30), h = nut_depth + eps, $fn = 6);
    // locating-pin clearance (only one motor uses it, both get it)
    translate([pin_x, y0, az]) rotate([-90,0,0]) cylinder(d = 5.2, h = wall_t + 2, $fn = 24);
}

// rest under the motor can + zip-tie path around it
module saddle() {
    translate([38, mot_in + 0.5, floor_top - eps])
        cube([10, body_w/2 - mot_in - 0.5, (az - can_d/2 - 0.3) - floor_top + eps]);
}
module saddle_tie() {
    slot(43, mot_in + 1.8, 4, 2.6);          // tie goes up between wall and can
    slot(43, body_w/2 - 1.2, 4, 2.6);        // notch at floor edge
}

module post(p) {
    translate([p[0], p[1], floor_top - eps]) cylinder(d = 9, h = deck_bot - floor_top + eps);
}

// perfboard tray: 4 L-shaped corner fences + riser pads, board corner at (x0, yc - W/2)
module pcb_tray(x0, yc, z) {
    L = pcb[0]; W = pcb[1]; t = 1.6; h = 4.5; leg = 8;
    z0 = z - eps;
    for (ox = [-1, 1], oy = [-1, 1]) {           // ox/oy = outward direction of this corner
        cx = x0 + (ox > 0 ? L : 0) + ox * 0.3;   // 0.3 mm fit clearance
        cy = yc + oy * (W/2 + 0.3);
        box([cx - ox*leg, cy, z0], [cx + ox*t, cy + oy*t, z0 + h]);
        box([cx, cy - oy*leg, z0], [cx + ox*t, cy + oy*t, z0 + h]);
        box([cx, cy, z0], [cx - ox*5, cy - oy*5, z0 + 2]);   // riser: solder joints clear
    }
}
// zip-tie slots on both sides of a tray (tie goes across the middle of the board)
module pcb_tie_slots(x0, yc) {
    for (s = [-1, 1]) slot(x0 + pcb[0]/2, yc + s*(pcb[1]/2 + 2.2), 3.6, 2.4);
}

// ---- power-bank cradle (lower deck) ----
module bat_saddle(x) {
    w = bat_d/2 + bat_clear + 4;
    difference() {
        translate([x - 3, -w, floor_top - eps]) cube([6, 2*w, bat_zc - floor_top + eps]);
        translate([x - 4, 0, bat_zc]) rotate([0, 90, 0]) cylinder(r = bat_d/2 + bat_clear, h = 8, $fn = 96);
    }
}
module bat_stop() {   // front stop so the bank can't slide forward
    translate([bat_x1 + 0.5, -10, floor_top - eps]) cube([3, 20, bat_zc - floor_top + eps]);
}
module bat_strap_slots() {   // zip tie or 10 mm velcro strap over the bank, next to each saddle
    for (x = bat_saddles) ym() slot(x + 9, bat_d/2 + bat_clear + 2, 10, 2.6);
}

// extra wire-management tie points (beside the bank)
module wire_tie_slots() {
    for (x = [30]) ym() slot(x, 20, 2.4, 3.6);
}

module caster_boss() {
    translate([caster_x, 0, floor_bot])
        cylinder(d = 2*c_screw + 9, h = c_zc + c_R + 2 - floor_bot);
}
module caster_cavity() {
    translate([caster_x, 0, c_zc]) sphere(r = c_R, $fn = 96);
    translate([caster_x, 0, 0]) cylinder(d = 4, h = 100);      // push-out hole
}
module caster_screw_holes() {
    for (dx = [-c_screw, c_screw])
        translate([caster_x + dx, 0, floor_bot - 1]) cylinder(d = self_tap, h = 11, $fn = 24);
}

module chassis() {
    difference() {
        union() {
            translate([0, 0, floor_bot]) linear_extrude(floor_t) outline2d();
            ym() motor_wall();
            ym() saddle();
            for (p = posts) ym() post(p);
            for (x = bat_saddles) bat_saddle(x);
            bat_stop();
            caster_boss();
        }
        ym() wall_holes();
        for (p = posts) ym() translate([p[0], p[1], floor_bot + 1.2]) cylinder(d = self_tap, h = 100, $fn = 24);
        ym() saddle_tie();
        bat_strap_slots();
        wire_tie_slots();
        caster_cavity();
        caster_screw_holes();
    }
}

// =====================================================================
//  CASTER RETAINER RING + BALL
// =====================================================================
module caster_ring() {
    difference() {
        union() {
            translate([caster_x, 0, c_zb]) cylinder(d = 2*c_R + 5, h = floor_bot - c_zb);
            translate([0, 0, floor_bot - 3]) linear_extrude(3) hull() {
                translate([caster_x, 0]) circle(d = 2*c_R + 5);
                for (dx = [-c_screw, c_screw]) translate([caster_x + dx, 0]) circle(d = 9);
            }
        }
        translate([caster_x, 0, c_zc]) sphere(r = c_R, $fn = 96);
        for (dx = [-c_screw, c_screw])
            translate([caster_x + dx, 0, 0]) cylinder(d = m3_clear, h = 50, $fn = 24);
    }
}

module caster_ball() { sphere(d = ball_d, $fn = 96); }

// =====================================================================
//  DECK (upper)
// =====================================================================
module deck() {
    difference() {
        union() {
            translate([0, 0, deck_bot]) linear_extrude(deck_t) outline2d();
            for (t = pcb_trays) pcb_tray(t[0], t[1], deck_top);
        }
        // screw holes onto posts
        for (p = posts) ym() translate([p[0], p[1], 0]) cylinder(d = m3_clear, h = 100, $fn = 24);
        // perfboard zip-tie slots
        for (t = pcb_trays) pcb_tie_slots(t[0], t[1]);
        // motor wires come up here, right above the motor can ends
        ym() hull() for (x = [53, 61]) translate([x, 30, 0]) cylinder(d = 8, h = 100);
        // rear notch: 5V/GND from the USB adapter come up over the back edge
        hull() for (x = [x_rear - 2, x_rear + 8]) translate([x, 0, 0]) cylinder(d = 10, h = 100);
        // camera mount screws
        ym() translate([cam_x + 12, cam_screw_y, 0]) cylinder(d = m3_clear, h = 100, $fn = 24);
    }
}

// =====================================================================
//  CAMERA MOUNT  (ESP32-CAM slides in from the top, camera facing +X)
// =====================================================================
module cam_mount_local() {
    wi   = cam_pcb_w/2 + 0.3;     // side-wall inner face
    wo   = wi + 3;                 // side-wall outer face
    xb   = 10;                     // back lip  10..12
    xs   = 12;                     // PCB slot  12..14.6
    xf   = xs + cam_slot;          // front lip 14.6..16.6
    base = 3;
    difference() {
        union() {
            // base plate
            translate([6, -(cam_screw_y + 4), 0]) cube([12, 2*(cam_screw_y + 4), base]);
            // side walls
            ym() translate([6, wi, 0]) cube([xf + 2 - 6, wo - wi, cam_H]);
            // front frame (window cut below)
            translate([xf, -wo, 0]) cube([2, 2*wo, cam_H]);
            // rear lips
            ym() translate([xb, cam_pcb_w/2 - cam_back_lip, base]) cube([2, wi - (cam_pcb_w/2 - cam_back_lip) + eps, cam_H - base]);
            // gussets
            ym() translate([6, wo - eps, 0]) rotate([90, 0, 90])
                linear_extrude(12) polygon([[0, 0], [4, 0], [0, 14]]);
        }
        // camera window: board is held by 1.5 mm strips along its edges
        translate([xf - 1, -(cam_pcb_w/2 - 1.5), base + 1.5]) cube([5, cam_pcb_w - 3, cam_H]);
        // base screw holes
        ym() translate([12, cam_screw_y, -1]) cylinder(d = m3_clear, h = 10, $fn = 24);
    }
}
module cam_mount() { translate([cam_x, 0, deck_top]) cam_mount_local(); }

// =====================================================================
//  PREVIEW-ONLY MODELS OF THE BOUGHT PARTS
// =====================================================================
module tt_motor_preview() {
    // +Y side motor
    color([0.95, 0.73, 0.26]) difference() {
        translate([mx0, mot_in, az - gb_h/2]) cube([gb_len, gb_t, gb_h]);
        for (dz = [-hole_sp/2, hole_sp/2]) translate([hole_x, mot_in - 1, az + dz]) rotate([-90,0,0]) cylinder(d = 3, h = 30);
    }
    color("silver") translate([mx0 + gb_len, mot_in + (gb_t - can_flat)/2, az]) rotate([0, 90, 0])
        intersection() { cylinder(d = can_d, h = mot_len - gb_len); translate([-15, 0, -1]) cube([30, can_flat, 40]); }
    color("white") translate([0, mot_in - shaft_stub, az]) rotate([-90,0,0]) cylinder(d = shaft_d, h = gb_t + 2*shaft_stub);
}
module wheel_preview() {
    y = mot_in + gb_t + wheel_gap;
    translate([0, y, az]) rotate([-90,0,0]) {
        color([0.12,0.12,0.12]) difference() { cylinder(d = wheel_d, h = wheel_w); translate([0,0,-1]) cylinder(d = wheel_d - 12, h = wheel_w + 2); }
        color([0.98, 0.82, 0.1]) difference() { cylinder(d = wheel_d - 12, h = wheel_w - 4); for (a = [0:60:300]) rotate(a) translate([14, 0, -1]) cylinder(d = 10, h = 40); }
    }
}
module battery_preview() {
    // cylinder lying in the lower-deck cradle, USB end at the rear
    color([0.2, 0.25, 0.3]) translate([bat_x0, 0, bat_zc]) rotate([0, 90, 0]) cylinder(d = bat_d, h = bat_l);
    // USB-A terminal adapter plugged into the rear port
    color([0.2, 0.2, 0.7]) translate([bat_x0 - 30, -8, bat_zc - 3]) cube([30, 16, 6]);
}
module esp32cam_preview() {
    translate([cam_x + 12, -cam_pcb_w/2, deck_top + 3]) {
        color([0.1, 0.1, 0.1]) cube([1.6, cam_pcb_w, 40.5]);
        color("silver") translate([1.6, 4, 22]) cube([3, 18, 17]);
        color([0.15,0.15,0.15]) translate([1.6, 9, 9]) cube([5, 9, 9]);
        color([0.3,0.3,0.35]) translate([4, 13.5, 13.5]) rotate([0,90,0]) cylinder(d = 7, h = 4);
        color("gold") for (y = [1.5, cam_pcb_w - 1.5]) for (i = [0:7]) translate([-9, y - 0.3, 6 + i*2.54]) cube([9, 0.6, 0.6]);
    }
}
module electronics_preview() {
    // two small perfboards on the deck; DRV8833 + 470uF on the first one
    for (t = pcb_trays) color([0.15, 0.5, 0.2]) translate([t[0], t[1] - pcb[1]/2, deck_top + 2]) cube([pcb[0], pcb[1], 1.6]);
    t = pcb_trays[1];
    color([0.45, 0.2, 0.7]) translate([t[0] + 4, t[1] - 9, deck_top + 3.6 + 7]) cube([18.5, 18, 1.6]);
    color("black") translate([t[0] + 4, t[1] - 9, deck_top + 3.6]) cube([2.5, 18, 7]);
    color([0.1, 0.2, 0.6]) translate([t[0] + 27, t[1] + 8, deck_top + 3.6]) cylinder(d = 10, h = 17);
}

module assembly(open = false) {
    color([0.92, 0.92, 0.95]) chassis();
    color([0.95, 0.45, 0.2]) caster_ring();
    color("white") translate([caster_x, 0, c_zc]) caster_ball();
    ym() { tt_motor_preview(); wheel_preview(); }
    battery_preview();
    if (!open) {
        color([0.25, 0.55, 0.95, 0.9]) deck();
        color([0.95, 0.45, 0.2]) cam_mount();
        electronics_preview();
        esp32cam_preview();
    }
}

// =====================================================================
//  OUTPUT (each part placed in its print orientation)
// =====================================================================
if (part == "assembly")         assembly();
else if (part == "assembly_open") assembly(open = true);   // lower deck only (deck removed)
else if (part == "chassis")     translate([0, 0, -floor_bot]) chassis();
else if (part == "deck")        translate([0, 0, -deck_bot]) deck();
else if (part == "caster_ring") translate([-caster_x, 0, floor_bot]) mirror([0, 0, 1]) caster_ring();
else if (part == "caster_ball") translate([0, 0, ball_d/2]) caster_ball();
else if (part == "cam_mount")   cam_mount_local();
else if (part == "fit_test") {      // the 3 fit-test parts on one plate, each in print orientation
    cam_mount_local();                                                                // X 6..19, Y +/-26.5
    translate([48, -8, 0]) translate([-caster_x, 0, floor_bot]) mirror([0, 0, 1]) caster_ring();
    translate([48, 22, ball_d/2]) caster_ball();
}
