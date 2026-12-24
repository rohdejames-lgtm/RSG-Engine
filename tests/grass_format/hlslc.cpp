// Compiles the shaders of a job file with d3dcompiler_47.dll as CRender::shader_compile does,
// and prints for each what CDetail::DetectFormat looks at.
// Job lines: name|source|folder for includes|second folder|profile|DEFINE=1;DEFINE=2
#include <windows.h>
#include <d3dcompiler.h>
#include <d3d11shader.h>
#include <cstdio>
#include <string>
#include <vector>
using std::string;

static bool load(const string& path, string& out)
{
	FILE* f = fopen(path.c_str(), "rb");
	if (!f)
		return false;
	char buffer[65536];
	out.clear();
	for (size_t n; (n = fread(buffer, 1, sizeof(buffer), f)) > 0;)
		out.append(buffer, n);
	fclose(f);
	return true;
}

struct Includer : ID3DInclude
{
	string first, second;
	HRESULT __stdcall Open(D3D_INCLUDE_TYPE, LPCSTR name, LPCVOID, LPCVOID* data, UINT* bytes) override
	{
		string lower = name, text;
		for (char& c : lower)
			c = char(tolower(c));
		if (!load(first + "/" + lower, text) && !load(second + "/" + lower, text))
			return E_FAIL;
		char* copy = new char[text.size() + 1];
		memcpy(copy, text.c_str(), text.size() + 1);
		*data = copy;
		*bytes = UINT(text.size());
		return S_OK;
	}
	HRESULT __stdcall Close(LPCVOID data) override
	{
		delete[] static_cast<const char*>(data);
		return S_OK;
	}
};

static std::vector<string> split(const string& s, char c)
{
	std::vector<string> out(1);
	for (char x : s)
		if (x == c)
			out.emplace_back();
		else if (x != '\r')
			out.back() += x;
	return out;
}

int main(int argc, char** argv)
{
	string jobs;
	if (argc < 2 || !load(argv[1], jobs))
		return 2;
	for (const string& line : split(jobs, '\n'))
	{
		const std::vector<string> job = split(line, '|');
		if (job.size() < 6)
			continue;
		string source;
		if (!load(job[1], source))
		{
			printf("%s|NOFILE|%s\n", job[0].c_str(), job[1].c_str());
			continue;
		}
		std::vector<string> names = split(job[5], ';');
		std::vector<D3D_SHADER_MACRO> macros;
		for (string& d : names)
		{
			const size_t eq = d.find('=');
			if (eq == string::npos)
				continue;
			d[eq] = 0;
			macros.push_back({d.c_str(), d.c_str() + eq + 1});
		}
		macros.push_back({nullptr, nullptr});
		Includer includer;
		includer.first = job[2];
		includer.second = job[3];
		ID3DBlob *code = nullptr, *errors = nullptr;
		const HRESULT hr = D3DCompile(source.data(), source.size(), "", macros.data(), &includer, "main",
			job[4].c_str(), D3DCOMPILE_PACK_MATRIX_ROW_MAJOR, 0, &code, &errors);
		if (FAILED(hr))
		{
			string text = errors ? string(static_cast<const char*>(errors->GetBufferPointer())) : "?";
			string message;
			for (const string& l : split(text, '\n'))
				if (l.find("error") != string::npos && message.empty())
					message = l;
			printf("%s|FAIL|%s\n", job[0].c_str(), message.c_str());
		}
		else
		{
			ID3D11ShaderReflection* r = nullptr;
			D3DReflect(code->GetBufferPointer(), code->GetBufferSize(), IID_ID3D11ShaderReflection, reinterpret_cast<void**>(&r));
			D3D11_SHADER_DESC desc;
			r->GetDesc(&desc);
			printf("%s|OK|in", job[0].c_str());
			for (UINT i = 0; job[4][0] == 'v' && i < desc.InputParameters; ++i)
			{
				D3D11_SIGNATURE_PARAMETER_DESC p;
				r->GetInputParameterDesc(i, &p);
				printf(" %s%u:%s%s", p.SemanticName, p.SemanticIndex,
					p.ComponentType == D3D_REGISTER_COMPONENT_SINT32 ? "int" : p.ComponentType == D3D_REGISTER_COMPONENT_UINT32 ? "uint" : "float",
					p.ReadWriteMask ? "" : "(unused)");
			}
			printf("|");
			for (UINT i = 0; i < desc.BoundResources; ++i)
			{
				D3D11_SHADER_INPUT_BIND_DESC b;
				r->GetResourceBindingDesc(i, &b);
				if (job[4][0] == 'v' && b.Type != D3D_SIT_CBUFFER && b.Type != D3D_SIT_SAMPLER)
					printf("t%u=%s ", b.BindPoint, b.Name);
			}
			printf("|");
			for (UINT i = 0; i < desc.ConstantBuffers; ++i)
			{
				ID3D11ShaderReflectionConstantBuffer* cb = r->GetConstantBufferByIndex(i);
				D3D11_SHADER_BUFFER_DESC b;
				cb->GetDesc(&b);
				for (UINT v = 0; v < b.Variables; ++v)
				{
					D3D11_SHADER_VARIABLE_DESC var;
					D3D11_SHADER_TYPE_DESC type;
					cb->GetVariableByIndex(v)->GetDesc(&var);
					cb->GetVariableByIndex(v)->GetType()->GetDesc(&type);
					const string n = var.Name;
					if (n == "array" || n == "exdata" || n == "benders_pos")
						printf("%s size %u class %d columns %u%s, ", var.Name, var.Size, int(type.Class), type.Columns,
							var.uFlags & D3D_SVF_USED ? "" : " unused");
				}
			}
			printf("\n");
			if (job.size() > 6 && !job[6].empty())
				if (FILE* f = fopen(job[6].c_str(), "wb"))
				{
					fwrite(code->GetBufferPointer(), 1, code->GetBufferSize(), f);
					fclose(f);
				}
		}
		fflush(stdout);
	}
	return 0;
}
