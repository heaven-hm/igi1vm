/* VM Runtime viewer: a vehicle / placed 3D object from a level's OBJECTS.QVM
 * (`kind = vehicle`).
 *
 * The section names the object placement in the level's OBJECTS.QVM and the
 * vehicle-script directory its physics object is defined in; the viewer runs
 * the game's own object/vehicle loading code and draws the object in the
 * scene world.  See runtime/src/viewer_vehicle.c for the contract.
 */
#ifndef IGI_VIEWER_VEHICLE_H
#define IGI_VIEWER_VEHICLE_H

/* Load the vehicle/object definitions and the level's model container, run
 * the level's edited OBJECTS script to place the object and draw it in the
 * viewer's scene.  `placement` is the placed task's id in OBJECTS.QVM ("" when
 * the section names none).  Returns 1 when the object is in the world. */
int viewer_vehicle_start(const char *placement);

/* Draw one frame of the placed object. */
void viewer_vehicle_frame(void);

#endif
