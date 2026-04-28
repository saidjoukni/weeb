NAME        := webserv

CXX         := c++
CXXFLAGS    := -Wall -Wextra -Werror -std=c++98 -fsanitize=address 
INCLUDES    := -I./src -I./src/cgi -I./src/http -I./src/server -I./src/config
RM          := rm -rf

# --- Directories ---
SRC_DIR     := src
OBJ_DIR     := obj

# --- Source Files ---
SRCS        := \
    $(SRC_DIR)/main.cpp \
    $(SRC_DIR)/config/ConfigFileParsing.cpp \
    $(SRC_DIR)/config/Location.cpp \
    $(SRC_DIR)/config/Server.cpp \
    $(SRC_DIR)/server/clientRead.cpp \
    $(SRC_DIR)/server/clientWrite.cpp \
    $(SRC_DIR)/server/logs.cpp \
    $(SRC_DIR)/server/startConnection.cpp \
    $(SRC_DIR)/server/utils.cpp \
    $(SRC_DIR)/http/HttpRequest.cpp \
    $(SRC_DIR)/http/HttpResponse.cpp \
    $(SRC_DIR)/http/HttpResponseMime.cpp \
    $(SRC_DIR)/http/HttpResponseParser.cpp \
    $(SRC_DIR)/http/HttpResponseUtils.cpp \
    $(SRC_DIR)/cgi/CGI.cpp \
    $(SRC_DIR)/cgi/Session.cpp

# --- Object Files ---
OBJS        := $(SRCS:$(SRC_DIR)/%.cpp=$(OBJ_DIR)/%.o)

# --- Rules ---
all: $(NAME)

$(NAME): $(OBJS)
	@$(CXX) $(CXXFLAGS) $(INCLUDES) -o $(NAME) $(OBJS)
	@echo "✅ $(NAME) compiled successfully!"

$(OBJ_DIR)/%.o: $(SRC_DIR)/%.cpp
	@mkdir -p $(@D)
	@$(CXX) $(CXXFLAGS) $(INCLUDES) -c $< -o $@

clean:
	@$(RM) $(OBJ_DIR)
	@echo "🧹 Objects cleaned!"

fclean: clean
	@$(RM) $(NAME)
	@echo "🧹 $(NAME) binary cleaned!"

re: fclean all

.PHONY: all clean fclean re