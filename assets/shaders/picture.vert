#version 460
#extension GL_GOOGLE_include_directive : require
#extension GL_EXT_buffer_reference : require
#extension GL_EXT_buffer_reference_uvec2 : require

// A tree far off as one of the pictures the cook drew of it (docs/rendering.md, "Pictures of trees"): a square before
// the ball it stands in, turned to the camera and no broader than its bounds.
#define PICTURE_VERTEX
#include "draw.glsl"
#include "frame.glsl"
#include "material_block.glsl"
#include "mesh_vertex.glsl"
#include "motion.glsl"
#include "picture.glsl"

invariant gl_Position;

// How sharply one picture gives way to the next.
const float kPictureSharp = 6.0;

// How far off what is seen of a picture may be from where rays have it, besides what the triangles they meet are out
// by, in metres: without it the crown's sunlit side is in its own shadow, by a tenth.
const float kPictureStray = 0.25;

vec4 PackedWind(TreeWind tree)
{
	return vec4(tree.lean, tree.swing, tree.own);
}

void main()
{
	Instance instance = instances[gl_InstanceIndex];
	vec4 ball = MaterialParameter(kPictureBall);
	vec3 box = MaterialParameter(kPictureBox).xyz;
	float across = MaterialParameter(kPictureGrid).y;
	float scale = length(instance.model[0].xyz);
	vec3 middle = (instance.model * vec4(ball.xyz, 1.0)).xyz;
	fragAxisX = instance.model[0].xyz / scale;
	fragAxisY = instance.model[1].xyz / scale;
	fragAxisZ = instance.model[2].xyz / scale;
	fragMiddle = vec4(middle, scale);
	fragFade = vec2(instance.fadeFrom, instance.fadeIn);
	fragStray = instance.meshlet.w + kPictureStray * scale;
	fragObject = instance.skin.w;
	TreeWind tree = WindAtTree(instance.model, frame.wind);
	fragWind = PackedWind(tree);
#ifdef DEPTH_PREPASS
	InstanceMotion motion = motions[gl_InstanceIndex];
	fragMoved = vec4((motion.lastModel * vec4(ball.xyz, 1.0)).xyz - middle, motion.frames);
	fragLastWind = PackedWind(WindAtTree(instance.model, frame.lastWind));
#endif

	// The three cells round the way it is seen from, those of the triangle of the grid it is in.
	float away = length(middle);
	vec3 toEye = -middle / away;
	vec2 place = PicturePlace(toEye * mat3(fragAxisX, fragAxisY, fragAxisZ), across);
	PictureCells cells = PictureCellsAt(place, across);
	fragCells = vec4(cells.first, cells.second);
	vec3 shares = pow(cells.shares, vec3(kPictureSharp));
	fragPick = vec4(shares.xy / (shares.x + shares.y + shares.z), cells.third);

	// Its bounds as they are seen, let out by as far as the wind has their top and their sides.
	float up = (ball.y + box.y) * scale;
	float swung = length(box.xz) * scale;
	float slack = length(tree.lean) * up * up + tree.swing * swung * swung;
	float nearest = away - ball.w * scale - slack;
	vec3 side = normalize(cross(vec3(0.0, 1.0, 0.0), toEye));
	vec3 over = cross(toEye, side);
	vec2 least = vec2(0.0);
	vec2 most = vec2(0.0);
	for (int index = 0; index < 8; ++index)
	{
		vec3 corner = (vec3(index & 1, (index >> 1) & 1, index >> 2) * 2.0 - 1.0) * box * scale;
		corner = mat3(fragAxisX, fragAxisY, fragAxisZ) * corner;
		vec2 seen = vec2(dot(corner, side), dot(corner, over)) * nearest / (away - dot(corner, toEye));
		least = min(least, seen);
		most = max(most, seen);
	}
	vec2 spread = mix(least - slack, most + slack, vec2(gl_VertexIndex & 1, gl_VertexIndex >> 1));
	vec3 at = toEye * (away - nearest) + side * spread.x + over * spread.y;
	gl_Position = frame.projection * frame.view * vec4(middle + at, 1.0);
}
