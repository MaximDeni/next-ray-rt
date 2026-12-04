// RTX: CPU classification only. Included inside the RT implementation namespace.
const u32 kGeomClassShift = 16;
const char* const kMatNames[] = { "unknown", "metal_bare", "metal_painted", "wood", "stone_concrete",
	"glass", "liquid", "ground", "rubber_plastic", "fabric", "skin_organic", "flora" };
struct RTMatClass { float rough_mean, rough_min, rough_max, artist_weight, f0, metal, detail, pad; };
static_assert(sizeof(RTMatClass) == 32, "RTX material class ABI");
// RTX: one GPU table, 32-byte rows: 0..11 classes, row 12 x = texture adjustment count, row 13 the global
// sliders, 16..31 metal recipes, 32.. per-texture adjustments (F8 editor, player marks) sorted by base-texture heap index.
const u32 kGeomFlora = 1u << 11;   // RTX: shading foliage (leaves, grass); kGeomTree only says how it is instanced
const u32 kGeomRecipeShift = 12;   // RTX: bits 12..15 metal recipe, 0 = off (the class model alone)
struct RTMetalRule { float prior, gloss_lo, gloss_hi, gloss_weight, rust_lo, rust_hi, rust_weight, dark_hi; };
static_assert(sizeof(RTMetalRule) == 32, "RTX metal recipe ABI");
const u32 kMatRowRecipes = 16, kMatRowTweaks = 32, kMatMaxTweaks = 1024, kMatRows = kMatRowTweaks + kMatMaxTweaks;
// RTX: a texture's adjustment as the GPU reads it (rt_common.hlsli RTTexTweak), two 32-byte rows; flags 1 metal off,
// 2 recipe, 4 roughness levels, 8 own metal parameters
struct RTTexTweak
{
	u32 tex, recipe, flags;
	float g_lo, g_hi, gamma, r_lo, r_hi;
	float strength, m_prior, m_gw, m_thr, m_soft, m_rust, m_dark, m_bright; // m_bright: the metal's F0 floor
};
static_assert(sizeof(RTTexTweak) == 64, "RTX texture adjustment ABI");
// RTX: the same by texture name, kept in rt_materials_user.ltx [texture_tweak2]
struct MatTweak
{
	bool off = false;
	int recipe = -1; // -1: as the config says
	bool levels = false; // roughness levels on the artist gloss (Substance Levels)
	float g_lo = 0.f, g_hi = 1.f, gamma = 1.f, r_lo = .2f, r_hi = .9f, strength = 1.f;
	bool metal = false; // own metal parameters (Histogram Scan on the gloss + prior/rust/dark)
	float m_prior = 0.f, m_gw = 1.f, m_thr = .12f, m_soft = .43f, m_rust = 1.f, m_dark = 0.f;
	// RTX: metal brightness, the lowest F0 luminance of this texture's metal (0: as the albedo gives). GAMMA's weapons
	// and much of the level metal have near-black albedo, so metal F0 = albedo made them as black as paint: the metal
	// sliders changed the mask but not the look
	float m_bright = 0.f;
	bool rough() const { return levels; }
	bool empty() const { return !off && recipe < 0 && !levels && !metal && m_bright <= 0.f; }
};
RTMatClass s_mat_classes[kMatRows] = {};
bool s_mat_loaded = false;
using MatRules = std::vector<std::pair<xr_string, u8>>;
MatRules s_mat_prefix, s_mat_override, s_mat_game;
MatRules s_metal_class, s_metal_prefix, s_metal_override, s_metal_contains; // value = recipe index
xr_vector<xr_string> s_metal_names; // recipe index -> name, [0] = off
std::map<xr_string, MatTweak> s_tweaks; // RTX: live per-texture adjustments (config + saved + the editor's session)
std::map<xr_string, MatTweak> s_tweaks_base; // RTX: those of the shipped config; the player's file keeps only differences
bool tweak_same(const MatTweak& a, const MatTweak& b)
{
	return a.off == b.off && a.recipe == b.recipe && a.levels == b.levels && a.metal == b.metal && a.g_lo == b.g_lo && a.g_hi == b.g_hi &&
		a.gamma == b.gamma && a.r_lo == b.r_lo && a.r_hi == b.r_hi && a.strength == b.strength && a.m_prior == b.m_prior &&
		a.m_gw == b.m_gw && a.m_thr == b.m_thr && a.m_soft == b.m_soft && a.m_rust == b.m_rust && a.m_dark == b.m_dark && a.m_bright == b.m_bright;
}
// RTX: per base-texture heap index, its s_bump index and xmaterial (the editor's 2D view samples them)
struct MatTexInfo { u32 bump = 0xFFFFFFFFu, xmtl = 0xFFFFFFFFu; };
std::map<u32, MatTexInfo> s_mat_texinfo;
struct MatCoverage { xr_string texture; u32 cls, source, triangles; float mesh_area; };
std::vector<MatCoverage> s_mat_coverage;
std::map<std::pair<u32,u32>,u32> s_mat_dynamic_triangles;
const char* const kMatSources[] = { "unknown", "override", "gamemtl", "prefix", "xmtl", "semantic" };
xr_string mat_name(LPCSTR name)
{
	xr_string n = name ? name : "";
	for (char& c : n) { if (c == '/') c = '\\'; if (c >= 'A' && c <= 'Z') c += 'a' - 'A'; }
	if (n.size() > 4 && n.substr(n.size() - 4) == ".dds") n.resize(n.size() - 4);
	return n;
}
u8 mat_id(LPCSTR name)
{
	for (u8 i = 0; i < 12; ++i) if (!strcmp(name, kMatNames[i])) return i;
	return 0;
}
// RTX: the player's own marks, kept beside the logs so a player finds and sends them
void metal_user_path(string_path& path) { FS.update_path(path, "$logs$", "rt_materials_user.ltx"); }
void metal_report_path(string_path& path) { FS.update_path(path, "$logs$", "rt_material_reports.txt"); }
// RTX: [texture_tweak] of the shipped config first (adjustments collected from players' reports), then the player's
int recipe_index(LPCSTR name)
{
	for (u32 r = 0; r < s_metal_names.size(); ++r) if (s_metal_names[r] == mat_name(name)) return int(r);
	return -1;
}
// RTX: "off, recipe, levels, g_lo, g_hi, gamma, r_lo, r_hi, strength, metal, prior, gloss weight, threshold, softness,
// rust, dark[, metal brightness]"; 's [texture_tweak] (balance/contrast) keeps only its recipe and metal-off
bool tweak_parse(LPCSTR value, MatTweak& t)
{
	string64 rec = "-"; int off = 0, lv = 0, mt = 0;
	const int n = sscanf(value, " %d , %63[^, ] , %d , %f , %f , %f , %f , %f , %f , %d , %f , %f , %f , %f , %f , %f , %f", &off, rec, &lv,
		&t.g_lo, &t.g_hi, &t.gamma, &t.r_lo, &t.r_hi, &t.strength, &mt, &t.m_prior, &t.m_gw, &t.m_thr, &t.m_soft, &t.m_rust, &t.m_dark,
		&t.m_bright);
	if (n < 2) return false;
	t.off = off != 0; t.recipe = recipe_index(rec); t.levels = n >= 9 && lv != 0; t.metal = n >= 16 && mt != 0;
	t.g_lo = clampr(t.g_lo, 0.f, 1.f); t.g_hi = clampr(t.g_hi, 0.f, 1.f); t.gamma = clampr(t.gamma, .1f, 5.f);
	t.r_lo = clampr(t.r_lo, .02f, 1.f); t.r_hi = clampr(t.r_hi, .02f, 1.f); t.strength = clampr(t.strength, 0.f, 1.f);
	t.m_prior = clampr(t.m_prior, 0.f, 1.f); t.m_gw = clampr(t.m_gw, 0.f, 1.f); t.m_thr = clampr(t.m_thr, 0.f, 1.f);
	t.m_soft = clampr(t.m_soft, .01f, 1.f); t.m_rust = clampr(t.m_rust, 0.f, 1.f); t.m_dark = clampr(t.m_dark, 0.f, 1.f);
	t.m_bright = n >= 17 ? clampr(t.m_bright, 0.f, 1.f) : 0.f;
	return true;
}
void tweak_section(CInifile& ini)
{
	LPCSTR key, value;
	if (ini.section_exist("texture_tweak")) // 
		for (u32 i = 0; i < ini.line_count("texture_tweak"); ++i) {
			if (!ini.r_line("texture_tweak", i, &key, &value) || !value) continue;
			float f[4]; string64 rec = ""; int off = 0;
			if (sscanf(value, "%f , %f , %f , %f , %63[^, ] , %d", &f[0], &f[1], &f[2], &f[3], rec, &off) < 6) continue;
			MatTweak t; t.off = off != 0; t.recipe = recipe_index(rec);
			if (t.empty()) s_tweaks.erase(mat_name(key)); else s_tweaks[mat_name(key)] = t;
		}
	if (ini.section_exist("texture_tweak2"))
		for (u32 i = 0; i < ini.line_count("texture_tweak2"); ++i) {
			MatTweak t;
			if (!ini.r_line("texture_tweak2", i, &key, &value) || !value || !tweak_parse(value, t)) continue;
			if (t.empty()) s_tweaks.erase(mat_name(key)); else s_tweaks[mat_name(key)] = t;
		}
}
void tweak_format(const MatTweak& t, LPSTR out, u32 size)
{
	xr_sprintf(out, size, "%d, %s, %d, %.3f, %.3f, %.3f, %.3f, %.3f, %.3f, %d, %.3f, %.3f, %.3f, %.3f, %.3f, %.3f, %.3f", t.off ? 1 : 0,
		t.recipe >= 0 && t.recipe < int(s_metal_names.size()) ? s_metal_names[t.recipe].c_str() : "-", t.levels ? 1 : 0,
		t.g_lo, t.g_hi, t.gamma, t.r_lo, t.r_hi, t.strength, t.metal ? 1 : 0, t.m_prior, t.m_gw, t.m_thr, t.m_soft, t.m_rust, t.m_dark,
		t.m_bright);
}
void metal_user_load(CInifile& base)
{
	s_tweaks.clear();
	tweak_section(base);
	s_tweaks_base = s_tweaks;
	string_path path; metal_user_path(path);
	// the file system's listing is cached from the start: a file the player deleted while playing is still "there"
	if (GetFileAttributesA(path) == INVALID_FILE_ATTRIBUTES) return;
	CInifile ini(path, TRUE, TRUE, FALSE);
	LPCSTR key, value;
	if (ini.section_exist("metal_off")) // marks
		for (u32 i = 0; i < ini.line_count("metal_off"); ++i)
			if (ini.r_line("metal_off", i, &key, &value)) s_tweaks[mat_name(key)].off = true;
	tweak_section(ini);
}
void metal_user_save()
{
	string_path path; metal_user_path(path);
	IWriter* w = FS.w_open(path);
	if (!w) { Msg("! RTX: cannot write %s", path); return; }
	w->w_string("; RTX: the player's material adjustments (F8 editor, rt_mat_edit). Delete a line to undo.");
	w->w_string("; texture = metal off, recipe (- as configured), levels on, gloss black, gloss white, gamma, roughness min, roughness max,");
	w->w_string(";           strength, own metal on, base metal, gloss weight, gloss threshold, softness, rust suppression, dark not metal,");
	w->w_string(";           metal brightness");
	w->w_string("[texture_tweak2]");
	for (const auto& t : s_tweaks) {
		const auto b = s_tweaks_base.find(t.first);
		if (b != s_tweaks_base.end() ? tweak_same(b->second, t.second) : t.second.empty()) continue;
		string512 v; tweak_format(t.second, v, sizeof(v));
		string1024 line; xr_sprintf(line, "%s = %s", t.first.c_str(), v);
		w->w_string(line);
	}
	FS.w_close(w);
}
u8 metal_id(LPCSTR name)
{
	const xr_string n = mat_name(name);
	for (u32 i = 0; i < s_metal_names.size(); ++i) if (s_metal_names[i] == n) return u8(i);
	Msg("! RTX: rt_materials.ltx: unknown metal recipe '%s' (off)", name);
	return 0;
}
void metal_load(CInifile& ini)
{
	s_metal_names.clear(); s_metal_names.push_back("off");
	s_metal_class.clear(); s_metal_prefix.clear(); s_metal_override.clear(); s_metal_contains.clear();
	for (u32 i = kMatRowRecipes; i < kMatRowRecipes + 16; ++i) s_mat_classes[i] = {};
	for (const auto& sect_ref : ini.sections()) { const auto* sect = &sect_ref;
		const xr_string name = mat_name(*sect->Name);
		if (name.compare(0, 13, "metal_recipe_") != 0) continue;
		if (s_metal_names.size() >= 16) { Msg("! RTX: more than 15 metal recipes, %s ignored", name.c_str()); continue; }
		RTMetalRule r = { 0.f, .12f, .55f, 1.f, .12f, .40f, 1.f, 0.f };
		float* fields[] = { &r.prior, &r.gloss_lo, &r.gloss_hi, &r.gloss_weight, &r.rust_lo, &r.rust_hi, &r.rust_weight, &r.dark_hi };
		const char* keys[] = { "prior", "gloss_lo", "gloss_hi", "gloss_weight", "rust_lo", "rust_hi", "rust_weight", "dark_hi" };
		for (u32 k = 0; k < 8; ++k) if (ini.line_exist(*sect->Name, keys[k])) *fields[k] = ini.r_float(*sect->Name, keys[k]);
		r.gloss_hi = _max(r.gloss_hi, r.gloss_lo + 1e-3f); r.rust_hi = _max(r.rust_hi, r.rust_lo + 1e-3f);
		memcpy(&s_mat_classes[kMatRowRecipes + s_metal_names.size()], &r, sizeof(r));
		s_metal_names.push_back(name.substr(13));
	}
	auto rules = [&](LPCSTR section, MatRules& dest) {
		if (!ini.section_exist(section)) return;
		for (u32 i = 0; i < ini.line_count(section); ++i) {
			LPCSTR key, value;
			if (ini.r_line(section, i, &key, &value)) dest.emplace_back(mat_name(key), metal_id(value));
		}
		std::stable_sort(dest.begin(), dest.end(), [](const auto& a, const auto& b) { return a.first.size() > b.first.size(); });
	};
	rules("metal_class", s_metal_class); rules("metal_prefix", s_metal_prefix); rules("metal_override", s_metal_override); rules("metal_contains", s_metal_contains);
	metal_user_load(ini);
	Msg("* RTX: metal recipes: %u (+off), %u class, %u prefix, %u name-part, %u override rules, %u player marks", u32(s_metal_names.size() - 1),
		u32(s_metal_class.size()), u32(s_metal_prefix.size()), u32(s_metal_contains.size()), u32(s_metal_override.size()), u32(s_tweaks.size()));
}
// Order (the player's adjustments apply on the GPU, rt_tex_tweak): exact texture -> name part (wood, grip, glass...) -> path prefix -> class default -> off.
// A metal class known only from the .thm material slot (source 4) is weak evidence: it takes [metal_class] metal_xmtl.
u8 metal_recipe(const xr_string& name, u8 cls, u8 source)
{
	for (const auto& r : s_metal_override) if (name == r.first) return r.second;
	for (const auto& r : s_metal_contains) if (name.find(r.first) != xr_string::npos) return r.second;
	for (const auto& r : s_metal_prefix) if (name.compare(0, r.first.size(), r.first) == 0) return r.second;
	const xr_string key = source == 4 ? "metal_xmtl" : kMatNames[cls];
	for (const auto& r : s_metal_class) if (r.first == key) return r.second;
	return 0;
}
// RTX: what a tree visual's vertex shader says it is. tree_s_* is the Blender_tree oNotAnTree path (vehicles,
// props instanced as trees), tree_branch the SSFX leaves; 0: no tree shader found
u32 tree_vs_kind(const ref_shader& sh)
{
	if (!sh._get()) return 0;
	for (u32 ei = 0; ei < 2; ++ei) {
		if (!sh->E[ei]._get() || sh->E[ei]->passes.empty()) continue;
		const SPass* pass = &*sh->E[ei]->passes[0];
		if (!pass->vs._get() || !*pass->vs->cName) continue;
		LPCSTR vs = *pass->vs->cName;
		if (strstr(vs, "tree_s_")) return 1;
		if (strstr(vs, "tree_branch")) return 3;
		if (strstr(vs, "tree_")) return 2;
	}
	return 0;
}
void mat_load()
{
	if (s_mat_loaded) return;
	s_mat_loaded = true;
	s_mat_prefix.clear(); s_mat_override.clear(); s_mat_game.clear();
	string_path path;
	FS.update_path(path, "$game_config$", "rtx\\rt_materials.ltx");
	if (!FS.exist(path)) { Msg("! RTX: missing rt_materials.ltx; classes disabled"); return; }
	CInifile ini(path, TRUE, TRUE, FALSE);
	for (u32 i = 0; i < 12; ++i)
	{
		xr_string section = xr_string("class_") + kMatNames[i];
		RTMatClass& c = s_mat_classes[i];
		c = { .8f, .04f, 1.f, .5f, .04f, 0.f, 0.f, 0.f };
		if (!ini.section_exist(section.c_str())) continue;
		float* fields[] = { &c.rough_mean, &c.rough_min, &c.rough_max, &c.artist_weight, &c.f0, &c.metal, &c.detail };
		const char* keys[] = { "rough_mean", "rough_min", "rough_max", "artist_weight", "f0", "metal", "detail" };
		for (u32 k = 0; k < 7; ++k) if (ini.line_exist(section.c_str(), keys[k]))
			*fields[k] = clampr(ini.r_float(section.c_str(), keys[k]), 0.f, 1.f);
		c.rough_max = _max(c.rough_min, c.rough_max);
	}
	auto rules = [&](LPCSTR section, MatRules& dest) {
		if (!ini.section_exist(section)) return;
		for (u32 i = 0; i < ini.line_count(section); ++i) {
			LPCSTR key, value;
			if (ini.r_line(section, i, &key, &value)) dest.emplace_back(mat_name(key), mat_id(value));
		}
		std::stable_sort(dest.begin(), dest.end(), [](const auto& a, const auto& b) { return a.first.size() > b.first.size(); });
	};
	rules("texture_prefix", s_mat_prefix); rules("texture_override", s_mat_override); rules("gamemtl", s_mat_game);
	Msg("* RTX: materials loaded: %u prefixes, %u overrides, %u gamemtl rules", u32(s_mat_prefix.size()), u32(s_mat_override.size()), u32(s_mat_game.size()));
	metal_load(ini);
}
u8 classify_material(CTexture* base, const ref_shader& sh, u16 gamemtl, u8& source)
{
	mat_load();
	const xr_string name = mat_name(base ? *base->cName : nullptr);
	for (const auto& r : s_mat_override) if (name == r.first) { source = 1; return r.second; }
	if (gamemtl != 0xFFFF && gamemtl < GMLib.CountMaterial()) {
		const xr_string game = mat_name(*GMLib.GetMaterialByIdx(gamemtl)->m_Name);
		for (const auto& r : s_mat_game) if (game.find(r.first) != xr_string::npos) { source = 2; return r.second; }
	}
	for (const auto& r : s_mat_prefix) if (name.compare(0, r.first.size(), r.first) == 0) { source = 3; return r.second; }
	// .thm values in [2,4) are metal regions; the default 1.0 is not evidence of a class.
	if (base && base->m_material >= 2.f && base->m_material < 4.f) { source = 4; return 1; }
	source = 0; return 0;
}
// RTX: temporary readbacks exist only during level classification, never per frame.
std::map<dx12::Buffer*, std::vector<u8>> s_mat_readbacks;
const std::vector<u8>& mat_read_buffer(dx12::Buffer* buffer)
{
	auto found = s_mat_readbacks.find(buffer);
	if (found != s_mat_readbacks.end()) return found->second;
	auto& bytes = s_mat_readbacks[buffer];
	if (!buffer) return bytes;
	D3D11_BUFFER_DESC desc = {}; buffer->GetDesc(&desc);
	desc.Usage = D3D11_USAGE_STAGING; desc.BindFlags = desc.MiscFlags = 0;
	desc.CPUAccessFlags = D3D11_CPU_ACCESS_READ; desc.StructureByteStride = 0;
	dx12::Buffer* copy = nullptr;
	if (FAILED(HW.pDevice->CreateBuffer(&desc,nullptr,&copy))) return bytes;
	HW.pContext->CopyResource(copy,buffer);
	D3D11_MAPPED_SUBRESOURCE mapped = {};
	if (SUCCEEDED(HW.pContext->Map(copy,0,D3D11_MAP_READ,0,&mapped))) {
		bytes.resize(desc.ByteWidth); memcpy(bytes.data(),mapped.pData,bytes.size());
		HW.pContext->Unmap(copy,0);
	}
	copy->Release(); return bytes;
}
struct MatSample { Fvector center, normal; };
float mat_geometry(const IRender_Mesh* mesh, const VBInfo& vi, u32 ibase, u32 triangles, std::vector<MatSample>& samples)
{
	const auto& vb = mat_read_buffer(mesh->p_rm_Vertices);
	const auto& ib = mat_read_buffer(mesh->p_rm_Indices);
	if (vb.empty() || ib.size() < size_t(ibase + triangles*3)*2) return -1.f;
	float area = 0.f;
	const u32 step = _max(1u,triangles/8u);
	for (u32 t=0; t<triangles; ++t) {
		Fvector v[3];
		for (u32 k=0;k<3;++k) {
			u16 idx; memcpy(&idx,ib.data()+size_t(ibase+t*3+k)*2,2);
			const size_t off=size_t(mesh->vBase+idx)*vi.stride+vi.pos_offset;
			if (off+12>vb.size()) return -1.f;
			memcpy(&v[k],vb.data()+off,12);
		}
		Fvector a,b,n; a.sub(v[1],v[0]); b.sub(v[2],v[0]); n.crossproduct(a,b);
		const float twice=n.magnitude(); if (twice<1e-6f) continue;
		area+=twice*.5f;
		if (t%step==0 && samples.size()<8) {
			MatSample sample; sample.center.add(v[0],v[1]).add(v[2]).mul(1.f/3.f);
			sample.normal=n; sample.normal.mul(1.f/twice); samples.push_back(sample);
		}
	}
	return area;
}
u16 mat_static_game(dxRender_Visual* v, const std::vector<MatSample>& samples)
{
	if (!g_pGameLevel || samples.empty()) return 0xFFFF;
	Fvector center,half; v->vis.box.getcenter(center); v->vis.box.getradius(half);
	half.x+=.05f; half.y+=.05f; half.z+=.05f;
	CDB::COLLIDER collider; collider.box_options(CDB::OPT_FULL_TEST);
	collider.box_query(g_pGameLevel->ObjectSpace.GetStaticModel(),center,half);
	const auto* tris=g_pGameLevel->ObjectSpace.GetStaticTris();
	const auto* verts=g_pGameLevel->ObjectSpace.GetStaticVerts();
	std::map<int,float> matched;
	u32 matched_samples=0;
	for (const auto& sample:samples) {
		int best=-1; float distance=.05f, best_area=0;
		for (auto* r=collider.r_begin();r!=collider.r_end();++r) {
			const auto& t=tris[r->id];
			if (t.material>=GMLib.CountMaterial()) continue;
			const auto* m=GMLib.GetMaterialByIdx(t.material);
			if (m->Flags.test(SGameMtl::flPassable|SGameMtl::flDynamic)) continue;
			Fvector e0,e1,n,d; e0.sub(verts[t.verts[1]],verts[t.verts[0]]); e1.sub(verts[t.verts[2]],verts[t.verts[0]]);
			n.crossproduct(e0,e1); const float area=n.magnitude(); if (area<1e-6f) continue;
			n.mul(1.f/area); if (fabsf(n.dotproduct(sample.normal))<.98f) continue;
			d.sub(sample.center,verts[t.verts[0]]); const float plane=n.dotproduct(d);
			if (fabsf(plane)>distance) continue;
			d.mad(n,-plane);
			const float aa=e0.dotproduct(e0),ab=e0.dotproduct(e1),bb=e1.dotproduct(e1);
			const float da=d.dotproduct(e0),db=d.dotproduct(e1),den=aa*bb-ab*ab;
			if (den<1e-12f) continue;
			const float u=(bb*da-ab*db)/den,w=(aa*db-ab*da)/den;
			if (u<-.01f || w<-.01f || u+w>1.01f) continue;
			best=r->id; distance=fabsf(plane); best_area=area;
		}
		if (best>=0) { ++matched_samples; matched[best]=best_area; }
	}
	if (matched_samples*4<samples.size()*3) return 0xFFFF;
	std::map<u16,float> votes; float total=0;
	for (const auto& r:matched) { votes[u16(tris[r.first].material)]+=r.second; total+=r.second; }
	for (const auto& vote:votes) if (vote.second>=.9f*total) return vote.first;
	return 0xFFFF;
}
void mat_assign(dxRender_Visual* v, GeomInfo& gi, const IRender_Mesh* mesh, const VBInfo& vi, u32 ibase, u32 triangles, bool level_static, bool record = true)
{
	u8 source = 0;
	CTexture* base = find_base_texture(v->shader, false);
	std::vector<MatSample> samples;
	const float area = record ? mat_geometry(mesh,vi,ibase,triangles,samples) : 0.f;
	u8 cls = classify_material(base, v->shader, level_static ? mat_static_game(v,samples) : 0xFFFF, source);
	if (gi.flags & kGeomTerrain) { cls = 7; source = 5; }
	// RTX: X-Ray instances vehicles and props through MT_TREE as well (Blender_tree oNotAnTree -> tree_s_*), so
	// kGeomTree + alpha test is not foliage. Leaves: alpha-tested tree geometry drawn by a tree/branch shader whose texture
	// rules do not name a hard surface. Everything not flora keeps its texture/gamemtl class (a ZAZ is metal_painted).
	bool flora = (gi.flags & kGeomGrass) != 0u;
	if (!flora && (gi.flags & kGeomTree)) {
		const u32 vs = tree_vs_kind(v->shader);
		// A real tree shader (tree_/tree_branch): its .thm material slot is no evidence (bark lands in the metal region),
		// only a texture rule naming a hard surface is. Leaves stay flora as before; opaque trunks become wood.
		const bool named_hard = (source == 1 || source == 3) && (cls == 1 || cls == 2 || cls == 4 || cls == 5 || cls == 8);
		if (vs != 1 && !named_hard) {
			if (gi.flags & kGeomAlphaTest) flora = true;
			else if (source == 4 || source == 0) { cls = 3; source = 5; }
		}
		static u32 s_tree_hard = 0;
		if (!flora && (vs == 1 || named_hard) && s_tree_hard++ < 32)
			Msg("* RTX: tree-instanced %s is a hard surface (vs %s, class %s)", base ? *base->cName : "?", vs == 1 ? "tree_s" : vs == 0 ? "none" : "tree", kMatNames[cls]);
	}
	if (flora) { cls = 11; source = 5; }
	const u8 recipe = (flora || (gi.flags & kGeomTerrain)) ? 0 : metal_recipe(mat_name(base ? *base->cName : nullptr), cls, source);
	gi.flags = (gi.flags & ~((0xFFu << kGeomClassShift) | (7u << 24u) | kGeomFlora | (15u << kGeomRecipeShift)))
		| (u32(cls) << kGeomClassShift) | (u32(source) << 24u) | (flora ? kGeomFlora : 0u) | (u32(recipe) << kGeomRecipeShift);
	if (gi.tex != 0xFFFFFFFFu && (gi.flags & kGeomTerrain) == 0u) {
		MatTexInfo& ti = s_mat_texinfo[gi.tex];
		if (gi.flags & (1u << 9u)) ti.bump = gi.pad;     // kGeomHasBump
		if (gi.flags & (1u << 10u)) ti.xmtl = gi.mat_id; // kGeomHasXmtl
	}
	// RTX: dynamic objects and the HUD are not in the level coverage; name each recipe texture once
	if (!record && recipe && base) {
		static std::set<xr_string> s_dyn_logged;
		if (s_dyn_logged.size() < 512 && s_dyn_logged.insert(mat_name(*base->cName)).second)
			Msg("* RTX: dynamic metal recipe %s: %s (class %s)", *base->cName, s_metal_names[recipe].c_str(), kMatNames[cls]);
	}
	if (!record) s_mat_dynamic_triangles[{gi.ib,gi.ib_offset}] = triangles;
	if (record) {
		s_mat_coverage.push_back({ mat_name(base ? *base->cName : nullptr), cls, source, triangles,
			area });
	}
}
void mat_log(bool dump)
{
	u64 geoms[12] = {}, triangles[12] = {}, sources[6] = {}, source_tris[6] = {}, total = 0;
	for (const auto& r : s_mat_coverage) { ++geoms[r.cls]; triangles[r.cls] += r.triangles; ++sources[r.source]; source_tris[r.source] += r.triangles; total += r.triangles; }
	Msg("* RTX: material coverage: level %s, %u unique static/tree geometries, %llu triangles (not instances)", g_pGameLevel ? *g_pGameLevel->name() : "none", u32(s_mat_coverage.size()), total);
	for (u32 i = 0; i < 12; ++i) Msg("* RTX: class %s: %llu geoms %.2f%%, %llu tris %.2f%%", kMatNames[i], geoms[i], 100.0 * geoms[i] / _max(size_t(1), s_mat_coverage.size()), triangles[i], 100.0 * triangles[i] / _max(u64(1), total));
	for (u32 i = 0; i < 6; ++i) Msg("* RTX: source %s: %llu geoms %.2f%%, %llu tris %.2f%%", kMatSources[i], sources[i],100.0*sources[i]/_max(size_t(1),s_mat_coverage.size()),source_tris[i],100.0*source_tris[i]/_max(u64(1),total));
	if (!dump) return;
	std::map<xr_string, float> unknown;
	for (const auto& r : s_mat_coverage) if (!r.cls) unknown[r.texture] += r.mesh_area;
	std::vector<std::pair<xr_string, float>> sorted(unknown.begin(), unknown.end());
	std::sort(sorted.begin(), sorted.end(), [](const auto& a, const auto& b) { return a.second > b.second; });
	for (const auto& r : sorted) Msg("* RTX: unknown texture %s, mesh area %.2f m2", r.first.c_str(), r.second);
}

void mat_log_dynamic(const std::vector<GeomInfo>& geoms)
{
	u64 counts[12]={}, tris[12]={}, sources[6]={}, source_tris[6]={};
	for (const auto& g:geoms) {
		const u32 cls=(g.flags>>16u)&255u, source=(g.flags>>24u)&7u;
		if (cls>=12 || source>=6) continue;
		const auto it=s_mat_dynamic_triangles.find({g.ib,g.ib_offset});
		const u32 n=it==s_mat_dynamic_triangles.end()?0:it->second;
		++counts[cls]; tris[cls]+=n; ++sources[source]; source_tris[source]+=n;
	}
	Msg("* RTX: material dynamic/HUD cache: %u meshes (full mesh triangles; unique cached geometries)",u32(geoms.size()));
	for (u32 i=0;i<12;++i) if (counts[i]) Msg("* RTX: dynamic class %s: %llu meshes, %llu tris",kMatNames[i],counts[i],tris[i]);
	for (u32 i=0;i<6;++i) if (sources[i]) Msg("* RTX: dynamic source %s: %llu meshes, %llu tris",kMatSources[i],sources[i],source_tris[i]);
}
