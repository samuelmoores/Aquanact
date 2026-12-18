#include "Engine/Core/ShaderProgram.h"
#include "Engine/Core/GLHeaders.h"
#include "Engine/Core/Root.h"
#include "Engine/Core/FileSystem.h"
#include <filesystem>
#include <fstream>
#include <sstream>
#include <iostream>

namespace
{
	std::filesystem::path ResolveShaderPath(const std::string& path)
	{
		const std::filesystem::path requested(path);
		if (requested.is_absolute())
			return requested;
#ifdef AQUANACT_GAME
		return Root::Current().FileSystemRef().ExecutableDirectory() / requested;
#else
		return requested;
#endif
	}

	bool ReadShaderFile(const std::string& requestedPath, std::string& contents)
	{
		const std::filesystem::path resolvedPath = ResolveShaderPath(requestedPath);
		std::ifstream file(resolvedPath);
		if (!file.is_open())
		{
			std::cerr << "Could not open shader file: " << resolvedPath.generic_string() << '\n';
			return false;
		}

		std::stringstream stream;
		stream << file.rdbuf();
		if (file.bad())
		{
			std::cerr << "Could not read shader file: " << resolvedPath.generic_string() << '\n';
			return false;
		}
		contents = stream.str();
	#ifdef __EMSCRIPTEN__
		// WebGL 2 accepts GLSL ES 3.00, while the shared desktop shader files use
		// GLSL 3.30/4.10. Adapt the version and add ES precision defaults at load.
		const std::size_t versionStart = contents.find("#version");
		if (versionStart != std::string::npos)
		{
			const std::size_t versionEnd = contents.find_first_of("\r\n", versionStart);
			contents.replace(versionStart,
				versionEnd == std::string::npos ? std::string::npos : versionEnd - versionStart,
				"#version 300 es");
			const std::size_t lineEnd = contents.find('\n', versionStart);
			if (lineEnd != std::string::npos)
				contents.insert(lineEnd + 1,
					"precision highp float;\n"
					"precision highp int;\n"
					"precision highp sampler2DArray;\n");
		}
	#endif
		return true;
	}
}

ShaderProgram::ShaderProgram()
    : m_programId(-1) {

}

ShaderProgram::~ShaderProgram()
{
	if (m_programId != (uint32_t)-1) glDeleteProgram(m_programId);
}

void ShaderProgram::load(const std::string& vertexShaderPath, const std::string& fragmentShaderPath)
{
    std::string vertexCode;
    std::string fragmentCode;
	if (!ReadShaderFile(vertexShaderPath, vertexCode)
		|| !ReadShaderFile(fragmentShaderPath, fragmentCode))
		return;

    const char* vShaderCode = vertexCode.c_str();
    const char* fShaderCode = fragmentCode.c_str();

    unsigned int vertex, fragment;
    int success;
    char infoLog[512];

    // vertex Shader
    vertex = glCreateShader(GL_VERTEX_SHADER);
    glShaderSource(vertex, 1, &vShaderCode, NULL);
    glCompileShader(vertex);
    // print compile errors if any
    glGetShaderiv(vertex, GL_COMPILE_STATUS, &success);
    if (!success)
    {
        glGetShaderInfoLog(vertex, 512, NULL, infoLog);
        throw std::runtime_error(vertexShaderPath + ": " + infoLog);
    };

    // similiar for Fragment Shader
    fragment = glCreateShader(GL_FRAGMENT_SHADER);
    glShaderSource(fragment, 1, &fShaderCode, NULL);
    glCompileShader(fragment);
    // print compile errors if any
    glGetShaderiv(fragment, GL_COMPILE_STATUS, &success);
    if (!success)
    {
        glGetShaderInfoLog(fragment, 512, NULL, infoLog);
        throw std::runtime_error(fragmentShaderPath + ": " + infoLog);
    };

    // shader Program
    m_programId = glCreateProgram();
    glAttachShader(m_programId, vertex);
    glAttachShader(m_programId, fragment);
    glLinkProgram(m_programId);
    // print linking errors if any
    glGetProgramiv(m_programId, GL_LINK_STATUS, &success);
    if (!success)
    {
        glGetProgramInfoLog(m_programId, 512, NULL, infoLog);
        throw std::runtime_error(vertexShaderPath + " + " + fragmentShaderPath + ": " + infoLog);
    }

    // delete the shaders as they're linked into our program now and no longer necessary
    glDeleteShader(vertex);
    glDeleteShader(fragment);
}

void ShaderProgram::load(const std::string& vertexShaderPath, const std::string& geometryShaderPath, const std::string& fragmentShaderPath)
{
    std::string vertexCode, geometryCode, fragmentCode;
	if (!ReadShaderFile(vertexShaderPath, vertexCode)
		|| !ReadShaderFile(geometryShaderPath, geometryCode)
		|| !ReadShaderFile(fragmentShaderPath, fragmentCode))
		return;

    int success;
    char infoLog[512];

    auto compile = [&](GLenum type, const char* src) {
        unsigned int id = glCreateShader(type);
        glShaderSource(id, 1, &src, NULL);
        glCompileShader(id);
        glGetShaderiv(id, GL_COMPILE_STATUS, &success);
        if (!success) { glGetShaderInfoLog(id, 512, NULL, infoLog); throw std::runtime_error(infoLog); }
        return id;
    };

    unsigned int vert = compile(GL_VERTEX_SHADER,   vertexCode.c_str());
    unsigned int geom = compile(GL_GEOMETRY_SHADER, geometryCode.c_str());
    unsigned int frag = compile(GL_FRAGMENT_SHADER, fragmentCode.c_str());

    m_programId = glCreateProgram();
    glAttachShader(m_programId, vert);
    glAttachShader(m_programId, geom);
    glAttachShader(m_programId, frag);
    glLinkProgram(m_programId);
    glGetProgramiv(m_programId, GL_LINK_STATUS, &success);
    if (!success) { glGetProgramInfoLog(m_programId, 512, NULL, infoLog); throw std::runtime_error(infoLog); }

    glDeleteShader(vert);
    glDeleteShader(geom);
    glDeleteShader(frag);
}

void ShaderProgram::activate() const
{
    glUseProgram(m_programId);
}

uint32_t ShaderProgram::GetID()
{
    return m_programId;
}

void ShaderProgram::setUniform(const std::string& uniformName, bool value) const
{
    glUniform1i(glGetUniformLocation(m_programId, uniformName.c_str()), (int32_t)value);
}

void ShaderProgram::setUniform(const std::string& uniformName, int32_t value) const
{
    glUniform1i(glGetUniformLocation(m_programId, uniformName.c_str()), value);
}

void ShaderProgram::setUniform(const std::string& uniformName, float value) const
{
    glUniform1f(glGetUniformLocation(m_programId, uniformName.c_str()), value);
}

void ShaderProgram::setUniform(const std::string& uniformName, const glm::vec2& value) const
{
    glUniform2fv(glGetUniformLocation(m_programId, uniformName.c_str()), 1, &value[0]);
}

void ShaderProgram::setUniform(const std::string& uniformName, const glm::vec3& value) const
{
    glUniform3fv(glGetUniformLocation(m_programId, uniformName.c_str()), 1, &value[0]);
}

void ShaderProgram::setUniform(const std::string& uniformName, const glm::vec4& value) const
{
    glUniform4fv(glGetUniformLocation(m_programId, uniformName.c_str()), 1, &value[0]);
}

void ShaderProgram::setUniform(const std::string& uniformName, const glm::mat2& value) const
{
    glUniformMatrix2fv(glGetUniformLocation(m_programId, uniformName.c_str()), 1, false, &value[0][0]);
}

void ShaderProgram::setUniform(const std::string& uniformName, const glm::mat3& value) const
{
    glUniformMatrix3fv(glGetUniformLocation(m_programId, uniformName.c_str()), 1, false, &value[0][0]);
}

void ShaderProgram::setUniform(const std::string& uniformName, const glm::mat4& value) const
{
    glUniformMatrix4fv(glGetUniformLocation(m_programId, uniformName.c_str()), 1, false, &value[0][0]);
}

void ShaderProgram::setUniform(const std::string& uniformName, const std::vector<glm::mat4>& values) const
{
    if (values.empty()) return;
    GLint boneUniformLocation = glGetUniformLocation(m_programId, uniformName.c_str());
    glUniformMatrix4fv(boneUniformLocation, values.size(), GL_FALSE, glm::value_ptr(values[0]));
}

void ShaderProgram::SetEditorUniformFloat(const std::string& name, float value)
{
	m_editorUniforms[name] = { EditorUniform::Type::Float, glm::vec4(value, 0.0f, 0.0f, 0.0f) };
}

void ShaderProgram::SetEditorUniformInt(const std::string& name, int32_t value)
{
	m_editorUniforms[name] = { EditorUniform::Type::Int, glm::vec4(static_cast<float>(value), 0.0f, 0.0f, 0.0f) };
}

void ShaderProgram::SetEditorUniformBool(const std::string& name, bool value)
{
	m_editorUniforms[name] = { EditorUniform::Type::Bool, glm::vec4(value ? 1.0f : 0.0f, 0.0f, 0.0f, 0.0f) };
}

void ShaderProgram::SetEditorUniformVec2(const std::string& name, const glm::vec2& value)
{
	m_editorUniforms[name] = { EditorUniform::Type::Vec2, glm::vec4(value, 0.0f, 0.0f) };
}

void ShaderProgram::SetEditorUniformVec3(const std::string& name, const glm::vec3& value)
{
	m_editorUniforms[name] = { EditorUniform::Type::Vec3, glm::vec4(value, 0.0f) };
}

void ShaderProgram::SetEditorUniformVec4(const std::string& name, const glm::vec4& value)
{
	m_editorUniforms[name] = { EditorUniform::Type::Vec4, value };
}

void ShaderProgram::ClearEditorUniforms()
{
	m_editorUniforms.clear();
}

void ShaderProgram::ApplyEditorUniforms() const
{
	for (const auto& [name, uniform] : m_editorUniforms)
	{
		switch (uniform.type)
		{
		case EditorUniform::Type::Float: setUniform(name, uniform.value.x); break;
		case EditorUniform::Type::Int: setUniform(name, static_cast<int32_t>(uniform.value.x)); break;
		case EditorUniform::Type::Bool: setUniform(name, uniform.value.x != 0.0f); break;
		case EditorUniform::Type::Vec2: setUniform(name, glm::vec2(uniform.value)); break;
		case EditorUniform::Type::Vec3: setUniform(name, glm::vec3(uniform.value)); break;
		case EditorUniform::Type::Vec4: setUniform(name, uniform.value); break;
		}
	}
}


