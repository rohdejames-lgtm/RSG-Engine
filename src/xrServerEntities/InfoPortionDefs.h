#pragma once


typedef shared_str INFO_DATA;
DEFINE_VECTOR(INFO_DATA, KNOWN_INFO_VECTOR, KNOWN_INFO_VECTOR_IT);

class CFindByIDPred
{
public:
	// The text it looks for was one variable for all, so two threads could search for each other's
	CFindByIDPred(const shared_str& element_to_find) : element(element_to_find) {}
	IC bool operator ()(const INFO_DATA& data) const { return data == element; }

private:
	shared_str element;
};
